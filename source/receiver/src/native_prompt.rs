// SPDX-License-Identifier: GPL-3.0-or-later
//! Optional VISE prompt. The two hosts have separate script schedulers.
//! Exchange timestamps only. Neither host calls into the other mod.
use super::*;
use core::{ffi::c_void, sync::atomic::{AtomicU64, Ordering}};

const TV: Vec3 = tv_target::JASON_TV_WORLD_CENTER;
const WALK_UP: f32 = 3.4;
const SEATING: f32 = 5.75;
const HEIGHT_LIMIT: f32 = 1.9;
const CENTER_TOLERANCE: f32 = 0.45;
// Include the vertical and model-centre offsets when revalidating a prop
// using a 3D distance. Only the native prompt uses this larger scan.
pub(super) const JASON_BIND_RANGE: f32 = 6.6;
const FRESH: u64 = 800; // allows one idle VIper worker handover

pub(super) fn jason(model: u64, center: Vec3) -> bool {
    model == tv_target::MODEL_JASON_LIVING_ROOM_TV && center.distance(TV) < CENTER_TOLERANCE
}

fn in_room(pos: Vec3) -> bool {
    let d = pos - TV;
    // A seated player can be lower and farther back than a standing one.
    // Jason's TV faces along X. Keep the old walk-up area, then extend only
    // across the seating area, on this floor and within sight of the TV.
    d.z.abs() < HEIGHT_LIMIT && (d.length() <= WALK_UP ||
        (d.y.abs() <= 2.75 && d.x*d.x + d.y*d.y <= SEATING*SEATING))
}

fn watching(camera: Vec3, forward: Vec3) -> bool {
    let to_screen = TV - camera;
    let d = to_screen.length();
    d > 0.12 && d < 12.0 && to_screen.dot(forward) > 0.48 * d
}

pub(super) fn nearby(g: &Game<'_>) -> bool {
    let Ok(player) = g.player() else { return false; };
    player.position().is_ok_and(in_room)
        && matches!(player.vehicle(), Ok(None))
        && matches!(player.death_state(), Ok(viper::DeathState::Alive))
        && !viper_rt::engine::cutscene_camera_active() && !g.is_aiming()
}

fn visible(g: &Game<'_>) -> bool {
    let cam = g.rendered_camera();
    if !watching(cam.position, math::look_direction(cam.rotation)) { return false; }
    // Low or offset third-person views may have furniture between the
    // camera and the middle of the display. Check the upper glass too.
    [TV, TV + Vec3::UP * 0.30].into_iter().any(|target| {
        let hit = g.raycast(cam.position, target, Hits::MAP, None).ok().flatten();
        !tv_target::is_raycast_occluded(cam.position, target, hit.map(|h| h.position))
    })
}

#[repr(C)]
#[derive(Default)]
struct Mail {
    enabled_at: AtomicU64,
    pressed_at: AtomicU64,
    busy_until: AtomicU64,
}
const _: () = assert!(core::mem::size_of::<Mail>() == 24);

impl Mail {
    fn withdraw(&self) {
        self.enabled_at.store(0, Ordering::Release);
        self.pressed_at.store(0, Ordering::Release);
    }
    fn step(&self, now: u64, eligible: bool) -> bool {
        if !eligible { self.withdraw(); return false; }
        let press = self.pressed_at.swap(0, Ordering::AcqRel);
        let previous = self.enabled_at.load(Ordering::Acquire);
        let fresh = |t| t != 0 && t <= now && now - t <= FRESH;
        if fresh(previous) && fresh(press) {
            self.withdraw();
            return true;
        }
        self.enabled_at.store(now, Ordering::Release);
        false
    }
}

type Handle = *mut c_void;
type Clock = unsafe extern "system" fn() -> u64;
type Unmap = unsafe extern "system" fn(*const c_void) -> i32;
struct View { ptr: *mut Mail, clock: Clock, unmap: Unmap }
impl View {
    fn connect() -> Option<Self> {
        type Open = unsafe extern "system" fn(u32, i32, *const u16) -> Handle;
        type Map = unsafe extern "system" fn(Handle, u32, u32, u32, usize) -> *mut Mail;
        type Close = unsafe extern "system" fn(Handle) -> i32;
        macro_rules! api {
            ($name:literal, $ty:ty) => {
                core::mem::transmute::<*const c_void,$ty>(win32::resolve_proc("kernel32.dll",$name)?)
            }
        }
        let pid = win32::current_process_id();
        if pid == 0 { return None; }
        let name: Vec<u16> = format!("Local\\Plex6.TV.2.{pid}\0").encode_utf16().collect();
        unsafe {
            let open = api!("OpenFileMappingW", Open);
            let map = api!("MapViewOfFile", Map);
            let close = api!("CloseHandle", Close);
            let clock = api!("GetTickCount64", Clock);
            let unmap = api!("UnmapViewOfFile", Unmap);
            let h = open(6, 0, name.as_ptr()); // FILE_MAP_READ | FILE_MAP_WRITE
            if h.is_null() { return None; }
            let ptr = map(h, 6, 0, 0, core::mem::size_of::<Mail>());
            close(h);
            if ptr.is_null() { return None; }
            let view = Self {ptr, clock, unmap};
            view.mail().withdraw();
            Some(view)
        }
    }
    fn mail(&self) -> &Mail { unsafe { &*self.ptr } }
    fn busy(&self) -> bool {
        self.mail().busy_until.load(Ordering::Acquire) > unsafe { (self.clock)() }
    }
    fn step(&self, eligible: bool) -> bool {
        self.mail().step(unsafe { (self.clock)() }, eligible)
    }
}
impl Drop for View {
    fn drop(&mut self) {
        self.mail().withdraw();
        unsafe { (self.unmap)(self.ptr.cast()); }
    }
}

#[derive(Default)]
pub(super) struct Prompt {
    link: Option<View>,
    check_at: u64,
    pause: GamePauseWatch,
    armed: bool,
}
impl Prompt {
    pub(super) fn busy(&self) -> bool { self.link.as_ref().is_some_and(View::busy) }
    pub(super) fn hide(&mut self) {
        if self.armed {
            if let Some(link) = &self.link { link.mail().withdraw(); }
            self.armed = false;
        }
    }
    pub(super) fn poll(&mut self, g: &Game<'_>, now: u64, blocked: bool) -> bool {
        if blocked { self.hide(); return false; }
        if now < self.check_at { return false; }
        if self.link.is_none() {
            self.link = View::connect();
            if self.link.is_some() { viper::log!("Plex6: VISE prompt connected"); }
        }
        let Some(link) = &self.link else { self.check_at = now + 5000; return false; };
        // No scene scan or texture work on approach. Only check view close to the TV.
        if link.busy() { self.hide(); return false; }
        let close = nearby(g);
        self.check_at = now + if close { 55 } else { 350 };
        let eligible = close && capture::is_game_foreground() && !any_viper_menu_open(now)
            && !self.pause.update(read_game_timer_ms(g), now) && visible(g);
        let selected = link.step(eligible);
        self.armed = eligible && !selected;
        // The full cutscene test enumerates scenes. Only run it on selection.
        selected && !g.cutscene_active()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    #[cfg(windows)]
    #[ignore = "run prompt/build.cmd test before the Windows host test"]
    fn real_vise_plugin_and_receiver() {
        extern crate std;
        use std::{thread::sleep,time::Duration,path::PathBuf};
        #[link(name="kernel32")]
        extern "system" {
            fn LoadLibraryW(name:*const u16) -> Handle;
            fn FreeLibrary(module:Handle) -> i32;
            fn GetProcAddress(module:Handle,name:*const u8) -> *const c_void;
        }
        let load = |file:&str| {
            let path = PathBuf::from(env!("CARGO_MANIFEST_DIR")).parent().unwrap()
                .join("prompt/build").join(file).canonicalize().unwrap();
            let wide:Vec<u16> = path.to_str().unwrap().encode_utf16().chain([0]).collect();
            let module=unsafe { LoadLibraryW(wide.as_ptr()) };
            assert!(!module.is_null());
            module
        };
        let mock = load("test/vise_core.dll");
        let plugin = load("Plex6TV.asi");
        let ptr = unsafe { GetProcAddress(mock, b"fixture\0".as_ptr()) };
        assert!(!ptr.is_null());
        let tick: extern "system" fn(i32)->i32 = unsafe { core::mem::transmute(ptr) };
        assert_eq!(tick(101),0); // a short API table must remain inactive
        assert!(View::connect().is_none());
        assert_eq!(tick(200),0);
        assert_eq!(tick(100),0);
        let link=View::connect().expect("receiver can open the VISE mailbox");
        assert!(!link.step(true));
        assert_eq!(tick(0),1);
        assert_eq!(tick(1),1); // press carried in from another action
        assert!(!link.step(true));
        assert_eq!(tick(3),0); // menu + X
        assert!(!link.step(true));
        assert_eq!(tick(0),1);
        assert_eq!(tick(5),0); // phone + X
        assert!(link.busy());
        assert_eq!(tick(17),0); // GameDeVIce native phone overlay + X
        assert!(link.busy());
        sleep(Duration::from_millis(350));
        assert!(!link.busy());
        assert!(!link.step(true));
        assert_eq!(tick(0),1);
        assert_eq!(tick(8),0); // invalidated by host
        sleep(Duration::from_millis(240));
        let seated = in_room(TV+Vec3::new(-4.55,1.3,-1.0))
            && watching(TV+Vec3::new(-6.1,1.2,0.22),Vec3::new(1.,0.,0.));
        assert!(seated);
        assert!(!link.step(seated));
        assert_eq!(tick(0),1);
        sleep(Duration::from_millis(175));
        assert_eq!(tick(1),0); // select the live prompt
        assert!(link.step(seated));
        assert!(!link.step(true)); // no double delivery
        assert_eq!(tick(0),0);
        sleep(Duration::from_millis(1050));
        assert_eq!(tick(0),0); // stale receiver
        assert!(!link.step(true));
        assert_eq!(tick(0),1);
        drop(link);
        assert_eq!(tick(0),0);
        assert!(tick(200)>=2);
        unsafe { assert_ne!(FreeLibrary(plugin),0); assert_ne!(FreeLibrary(mock),0); }
    }
    #[test]
    fn only_jason_screen_in_reach_and_in_view() {
        assert!(jason(tv_target::MODEL_JASON_LIVING_ROOM_TV, TV));
        assert!(!jason(tv_target::MODEL_HOTEL_TV, TV));
        assert!(!jason(tv_target::MODEL_JASON_LIVING_ROOM_TV, TV + Vec3::UP));
        assert!(in_room(TV + Vec3::new(-2.1, 0., -0.6)));
        assert!(!in_room(TV + Vec3::UP * 2.5));
        assert!(!in_room(TV + Vec3::new(6., 0., 0.)));
        let x = Vec3::new(1., 0., 0.);
        assert!(watching(TV - x * 4., x));
        assert!(!watching(TV - x * 4., -x));
        assert!(!watching(TV, x));
    }
    #[test]
    fn seating_area_is_eligible_through_binding_without_extending_power_controls() {
        let x = Vec3::new(1.,0.,0.);
        for side in [-1.,1.] {
            for seat in [Vec3::new(side*3.4,1.3,-1.15), Vec3::new(side*4.9,-2.7,-1.),
                         Vec3::new(side*5.74,0.,-1.89)] {
                let player = TV + seat;
                assert!(in_room(player));
                let center = TV - x*(side*0.44);
                assert!(jason(tv_target::MODEL_JASON_LIVING_ROOM_TV,center));
                assert!(tv_target::cached_tv_within_range(center,player,JASON_BIND_RANGE));
                assert!(!tv_target::cached_tv_within_range(TV,player,WALK_UP));
            }
        }
        assert!(watching(TV - x*9.6, Vec3::new(0.6,0.8,0.)));
        assert!(!watching(TV - x*4., Vec3::new(0.,1.,0.)));
        assert!(!in_room(TV + Vec3::new(-4.,3.0,0.)));
        assert!(!in_room(TV + Vec3::new(-4.,0.,2.)));
        assert!(!in_room(TV + Vec3::new(-5.5,2.6,0.)));
    }
    #[test]
    fn native_press_requires_recent_continuous_eligibility_and_is_consumed_once() {
        let mail = Mail::default();
        let press = |t| mail.pressed_at.store(t, Ordering::Release);
        press(90);
        assert!(!mail.step(100, true));
        press(120);
        assert!(mail.step(165, true));
        assert!(!mail.step(200, true));
        press(234);
        assert!(!mail.step(250, false));
        assert!(!mail.step(310, true));
        press(320);
        assert!(!mail.step(1400, true));
        press(1500);
        assert!(!mail.step(1450, true));
    }
}
