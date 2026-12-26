// SPDX-License-Identifier: GPL-3.0-or-later
//! Optional VISE prompt. The two hosts have separate script schedulers.
//! Exchange timestamps only. Neither host calls into the other mod.
use super::*;
use super::vsrf::App;
use core::{ffi::c_void, sync::atomic::{AtomicU32, AtomicU64, Ordering}};

const TV: Vec3 = tv_target::JASON_TV_WORLD_CENTER;
const WALK_UP: f32 = 3.4;
const SEATING: f32 = 5.75;
const HEIGHT_LIMIT: f32 = 1.9;
pub(super) const BIND_RANGE: f32 = 6.6;
const FRESH: u64 = 800; // allows one idle VIper worker handover
const PROMPT_INTERVAL: u64 = 55;

pub(super) fn same(a: &TvCandidate, b: &TvCandidate) -> bool {
    a.entity_ptr == b.entity_ptr && a.pool_type == b.pool_type &&
        a.model_hash == b.model_hash && a.shader_group == b.shader_group &&
        a.drawable == b.drawable && a.world_center.distance(b.world_center) < 0.20
}

// Seating extends along the screen's own normal, including diagonal panels.
fn in_reach(pos: Vec3, center: Vec3, normal: Vec3) -> bool {
    let d = pos - center;
    let lateral = (d.x * normal.y - d.y * normal.x).abs();
    d.z.abs() < HEIGHT_LIMIT && (d.length() <= WALK_UP ||
        (lateral <= 2.75 && d.x*d.x + d.y*d.y <= SEATING*SEATING))
}

fn alignment(camera: Vec3, forward: Vec3, screen: Vec3) -> Option<f32> {
    let to = screen - camera;
    let d = to.length();
    if !(d > 0.12 && d < 12.) { return None; }
    let dot = to.dot(forward) / d;
    (dot > 0.48).then_some(dot)
}

fn position(g: &Game<'_>) -> Option<Vec3> {
    let player = g.player().ok()?;
    if !matches!(player.vehicle(), Ok(None))
        || !matches!(player.death_state(), Ok(viper::DeathState::Alive))
        || viper_rt::engine::cutscene_camera_active() || g.is_aiming() { return None; }
    player.position().ok().filter(|&p| is_valid_world_pos(p))
}

fn living_room(c: &TvCandidate) -> bool {
    room::Panel::LIVING_ROOM.matches(c.model_hash, c.world_center)
}

pub(super) fn nearby(g: &Game<'_>, panel: &TvCandidate) -> bool {
    position(g).is_some_and(|p| if living_room(panel) { in_room(p) }
        else { in_reach(p, panel.world_center, panel.screen_normal) })
        && tv_target::same_live_panel(panel)
}

// A busy shape-test queue is inconclusive. Accept either clear sightline,
// respect an actual wall hit and keep the old prompt if neither probe ran.
fn visible(center: Vec3, lift: f32, mut clear: impl FnMut(Vec3) -> Option<bool>) -> bool {
    let mut blocked = false;
    for point in [center, center + Vec3::UP * lift] {
        match clear(point) {
            Some(true) => return true,
            Some(false) => blocked = true,
            None => {}
        }
    }
    !blocked
}

fn choose<'a>(panels: impl Iterator<Item=&'a TvCandidate>, pos: Vec3, camera: Vec3,
              forward: Vec3, previous: Option<&TvCandidate>,
              mut clear: impl FnMut(&TvCandidate)->bool) -> Option<&'a TvCandidate> {
    let mut best = None;
    let mut score = f32::NEG_INFINITY;
    for c in panels {
        if !c.is_confirmed_tv() || !in_reach(pos, c.world_center, c.screen_normal) { continue; }
        let Some(dot) = alignment(camera, forward, c.world_center) else { continue; };
        // Prefer the screen being looked at. A small margin prevents jitter
        // between adjacent panels and never overrides a blocked sightline.
        let rank = dot - 0.022 * pos.distance(c.world_center)
            + if previous.is_some_and(|p|same(p,c)) {0.025} else {0.};
        if rank > score && clear(c) {
            score = rank;
            best = Some(c);
        }
    }
    best
}

fn in_room(pos: Vec3) -> bool { in_reach(pos, TV, Vec3::new(-1.,0.,0.)) }
fn watching(camera: Vec3, forward: Vec3) -> bool { alignment(camera, forward, TV).is_some() }

// Jason's measured TV can offer its actions immediately, even when the
// streamed entity list is still empty. A press always needs a live prop.
enum Target {
    LivingRoom,
    Live(TvCandidate),
}

impl Target {
    fn matches(&self, other: &Self) -> bool {
        match (self,other) {
            (Self::LivingRoom,Self::LivingRoom) => true,
            (Self::Live(a),Self::Live(b)) => same(a,b),
            _ => false,
        }
    }

    fn panel(self, locked: Option<&TvCandidate>, screens: &[TvCandidate],
             live: impl Fn(&TvCandidate) -> bool,
             recover: impl FnOnce() -> Option<TvCandidate>) -> Option<TvCandidate> {
        match self {
            Self::Live(c) => live(&c).then_some(c),
            Self::LivingRoom => locked.into_iter().chain(screens)
                .find(|c| living_room(c) && live(c)).cloned()
                .or_else(|| recover().filter(|c| living_room(c) && live(c))),
        }
    }
}

fn select_target<'a>(panels: impl Iterator<Item=&'a TvCandidate>, pos: Vec3, camera: Vec3,
                     forward: Vec3, previous: Option<&Target>,
                     live: impl Fn(&TvCandidate) -> bool,
                     mut clear: impl FnMut(Vec3) -> Option<bool>) -> Option<Target> {
    if in_room(pos) && watching(camera,forward) && visible(TV,0.30,&mut clear) {
        return Some(Target::LivingRoom);
    }
    let last = match previous { Some(Target::Live(c)) => Some(c), _ => None };
    // The camera's saved flip and focus-side calibration apply when watching.
    // They must not hide a native action when approaching a rotated TV.
    choose(panels.filter(|c| !living_room(c)),pos,camera,forward,last,|c| {
        live(c) && visible(c.world_center,(c.height_m()*0.38).min(0.45),&mut clear)
    }).cloned().map(Target::Live)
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
pub(super) struct Shared { pub(super) ptr: *mut u8, clock: Clock, unmap: Unmap }
impl Shared {
    pub(super) fn open(channel:&str, bytes:usize) -> Option<Self> {
        type Open = unsafe extern "system" fn(u32, i32, *const u16) -> Handle;
        type Map = unsafe extern "system" fn(Handle, u32, u32, u32, usize) -> *mut u8;
        type Close = unsafe extern "system" fn(Handle) -> i32;
        macro_rules! api {
            ($name:literal, $ty:ty) => {
                core::mem::transmute::<*const c_void,$ty>(win32::resolve_proc("kernel32.dll",$name)?)
            }
        }
        // A console host may not have loaded user32 yet, so resolve only kernel32.
        let pid = unsafe { api!("GetCurrentProcessId", unsafe extern "system" fn()->u32)() };
        if pid == 0 { return None; }
        let name: Vec<u16> = format!("Local\\{channel}.{pid}\0").encode_utf16().collect();
        unsafe {
            let open = api!("OpenFileMappingW", Open);
            let map = api!("MapViewOfFile", Map);
            let close = api!("CloseHandle", Close);
            let clock = api!("GetTickCount64", Clock);
            let unmap = api!("UnmapViewOfFile", Unmap);
            let h = open(6, 0, name.as_ptr()); // FILE_MAP_READ | FILE_MAP_WRITE
            if h.is_null() { return None; }
            let ptr = map(h, 6, 0, 0, bytes);
            close(h);
            if ptr.is_null() { return None; }
            Some(Self {ptr, clock, unmap})
        }
    }
    pub(super) fn stamp(&self) -> u64 { unsafe { (self.clock)() } }
}
impl Drop for Shared {
    fn drop(&mut self) { unsafe { (self.unmap)(self.ptr.cast()); } }
}
struct View(Shared, bool);
impl View {
    fn connect(app:App) -> Option<Self> {
        let name=if app==App::Digamma {"Digamma.TV.2"} else {"Plex6.TV.2"};
        let extended = (app == App::Digamma).then(|| Shared::open(name, 32)).flatten();
        let view = match extended {
            Some(map) => Self(map, true),
            None => Self(Shared::open(name, core::mem::size_of::<Mail>())?, false),
        };
        view.mail().withdraw();
        view.set_combo(false);
        Some(view)
    }
    // Windows can round a legacy mapping up to a page. Only a negotiated
    // DGP1 extension allows access to the combined native A prompt flag.
    fn set_combo(&self, enabled: bool) -> bool {
        if !self.1 { return false; }
        unsafe {
            let field = |offset| &*self.0.ptr.add(offset).cast::<AtomicU32>();
            if field(24).load(Ordering::Acquire) != 0x31504744 { return false; }
            field(28).store(enabled as u32, Ordering::Release);
        }
        enabled
    }
    fn mail(&self) -> &Mail { unsafe { &*self.0.ptr.cast::<Mail>() } }
    fn busy(&self) -> bool {
        self.mail().busy_until.load(Ordering::Acquire) > self.0.stamp()
    }
    fn step(&self, eligible: bool) -> bool {
        self.mail().step(self.0.stamp(), eligible)
    }
}
impl Drop for View {
    fn drop(&mut self) {
        self.mail().withdraw();
        self.set_combo(false);
    }
}

#[derive(Default)]
pub(super) struct Prompt {
    links: [Option<View>;2],
    reconnect_at: u64,
    check_at: u64,
    pause: GamePauseWatch,
    search: tv_target::NearbyPanels,
    origin: Option<Vec3>,
    target: Option<Target>,
    report_at: u64,
    armed_at: u64,
    x_ready: bool,
    x_tap: Option<u64>,
}

fn resolve(pressed: [bool;2]) -> Option<App> {
    match pressed {
        [true, false] => Some(App::Plex),
        [false, true] => Some(App::Digamma),
        _ => None,
    }
}

impl Prompt {
    pub(super) fn busy(&self) -> bool { self.links.iter().flatten().any(View::busy) }
    pub(super) fn hide(&mut self) {
        if self.target.take().is_some() {
            for link in self.links.iter().flatten() { link.mail().withdraw(); link.set_combo(false); }
        }
        self.origin = None;
        self.x_ready = false;
        self.x_tap = None;
    }
    fn suspend(&mut self, now: u64, reason: &str) {
        if now >= self.report_at && self.links.iter().any(Option::is_some) {
            viper::log!("TV: native prompts suspended ({})",reason);
            self.report_at = now.saturating_add(15000);
        }
        self.hide();
    }
    // A is already covered by the Digamma plugin. The older Plex6 plugin
    // relies on INPUT_CONTEXT_X, which a seated activity can consume.
    fn sample_x(&mut self, now: u64, bits: u16, moving: bool) {
        if self.x_ready && bits == pad::BTN_X && !moving && now.saturating_sub(self.armed_at) >= 180 {
            self.x_tap = Some(now);
        }
        self.x_ready = !moving && bits == 0;
    }

    pub(super) fn poll(&mut self, g: &Game<'_>, now: u64, blocked: bool,
                       locked: Option<&TvCandidate>) -> Option<(App,TvCandidate)> {
        if blocked { self.hide(); return None; }
        if self.busy() { self.suspend(now,"phone or menu"); return None; }
        // Honor the same handover window as both VISE mailboxes.
        if self.target.is_some() && now > self.check_at.saturating_add(FRESH-PROMPT_INTERVAL) { self.hide(); }
        if self.target.is_some() && self.links[0].is_some() {
            let (bits, moving) = read_plex_pad(now);
            self.sample_x(now, bits, moving);
        }
        if now < self.check_at {
            if let Some(pos) = self.origin { self.search.advance(pos,now); }
            return None;
        }
        if now >= self.reconnect_at {
            for (link,app) in self.links.iter_mut().zip([App::Plex, App::Digamma]) {
                if link.is_none() {
                    *link=View::connect(app);
                    if link.is_some() { viper::log!("TV: {:?} VISE prompt connected",app); }
                }
            }
            self.reconnect_at=now+5000;
        }
        if self.links.iter().all(Option::is_none) { self.check_at=self.reconnect_at; return None; }
        self.check_at = now + 250;
        let Some(pos) = position(g) else { self.suspend(now,"player unavailable"); return None; };
        if !capture::is_game_foreground() { self.suspend(now,"game in background"); return None; }
        if any_viper_menu_open(now) || self.busy() { self.suspend(now,"phone or menu"); return None; }
        if self.pause.update(read_game_timer_ms(g),now) { self.suspend(now,"game paused"); return None; }
        self.origin = Some(pos);
        self.search.advance(pos,now);
        let cam = g.rendered_camera();
        let screens = locked.into_iter().chain(self.search.screens.iter());
        let selected = select_target(screens, pos, cam.position, math::look_direction(cam.rotation),
            self.target.as_ref(), tv_target::same_live_panel, |point| {
                g.raycast(cam.position,point,Hits::MAP,None).ok().map(|hit|
                    !tv_target::is_raycast_occluded(cam.position,point,hit.map(|h|h.position)))
            });
        let Some(target) = selected else {
            if now >= self.report_at && (in_room(pos) || !self.search.screens.is_empty()) {
                viper::log!("TV: no visible prompt target (living room={}, facing={}, scanned={})",
                    in_room(pos),watching(cam.position,math::look_direction(cam.rotation)),self.search.screens.len());
                self.report_at = now.saturating_add(15000);
            }
            self.hide();
            self.origin = Some(pos);
            self.check_at = now + if self.search.screens.is_empty() {200} else {100};
            return None;
        };
        self.check_at = now + PROMPT_INTERVAL;
        if self.target.as_ref().is_some_and(|old| !old.matches(&target)) {
            // Clear both prompts before presenting a different physical TV.
            // A late press for one screen must never start the other.
            self.hide();
            self.check_at = now + 150;
            return None;
        }
        if self.target.is_none() {
            self.armed_at = now;
            match &target {
                Target::LivingRoom => viper::log!("TV: native prompts enabled for Jason's living room"),
                Target::Live(c) => viper::log!("TV: native prompts enabled for {}",c.short_label()),
            }
        }
        // Seated interactions can suppress the native X slot. Advertise both
        // choices in the A slot, keeping the neutral-gated X edge above.
        let combo = self.links[1].as_ref().is_some_and(|v| v.set_combo(self.links[0].is_some()));
        let mut pressed = [
            self.links[0].as_ref().is_some_and(|v| v.step(!combo)),
            self.links[1].as_ref().is_some_and(|v| v.step(true)),
        ];
        if self.x_tap.is_some_and(|t| now.saturating_sub(t) <= 160) {
            pressed[0] = true;
        }
        self.x_tap = None;
        if pressed == [false,false] {self.target = Some(target); return None;}
        // A press can only be consumed after a previous eligible tick.
        self.hide();
        if g.cutscene_active() {return None;}
        let app = resolve(pressed)?;
        let panel = target.panel(locked, &self.search.screens, tv_target::same_live_panel,
            || tv_target::recover_pinned_panel(room::Panel::LIVING_ROOM,None,pos));
        if panel.is_none() {
            viper::log!("TV: {:?} selection cancelled, waiting for the selected TV prop",app);
            let _=g.notify("TV still loading. Try again in a moment.");
        }
        panel.map(|c|(app,c))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
use super::vsrf::App;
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
        let plugin = load("DigammaTV.asi");
        let ptr = unsafe { GetProcAddress(mock, b"fixture\0".as_ptr()) };
        assert!(!ptr.is_null());
        let tick: extern "system" fn(i32)->i32 = unsafe { core::mem::transmute(ptr) };
        assert_eq!(tick(101),0); // a short API table must remain inactive
        assert!(View::connect(App::Digamma).is_none());
        assert_eq!(tick(200),0);
        assert_eq!(tick(100),0);
        let link=View::connect(App::Digamma).expect("receiver can open the VISE mailbox");
        let ptr = unsafe { GetProcAddress(mock, b"fixtureLabel\0".as_ptr()) };
        assert!(!ptr.is_null());
        let label: extern "system" fn()->i32 = unsafe { core::mem::transmute(ptr) };
        assert!(View::connect(App::Plex).is_none());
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
        // Exercise actual target selection while discovery and shape tests
        // are unavailable, as happens when entering the living room.
        let seated = select_target(core::iter::empty(),TV+Vec3::new(-4.55,1.3,-1.0),
            TV+Vec3::new(-6.1,1.2,0.22),Vec3::new(1.,0.,0.),None,|_|false,|_|None).is_some();
        assert!(seated);
        assert!(link.set_combo(true));
        assert!(!link.step(seated));
        assert_eq!(tick(0),1);
        assert_eq!(label(),2);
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
        unsafe { assert_ne!(FreeLibrary(plugin),0); }

        // Keep the same VISE host, but simulate the controller when the
        // couch action wins and prompt_pressed never supplies a native edge.
        let simulated = load("test/DigammaTV.asi");
        let ptr = unsafe { GetProcAddress(simulated, b"fixtureController\0".as_ptr()) };
        assert!(!ptr.is_null());
        let pad: extern "system" fn(u32,u16,i16,u8,u8,i32) = unsafe { core::mem::transmute(ptr) };
        assert_eq!(tick(100),0);
        let link=View::connect(App::Digamma).unwrap();
        assert!(!link.step(seated));
        pad(1,0,0,0,0,1);
        assert_eq!(tick(0),1);
        sleep(Duration::from_millis(160));
        assert!(!link.step(seated));
        pad(1,pad::BTN_A,0,0,0,1);
        assert_eq!(tick(0),0);
        assert!(link.step(seated));
        assert!(!link.step(seated));
        assert_eq!(tick(1),0); // a delayed native edge cannot launch twice
        assert!(!link.step(seated));
        drop(link);
        // Hand a full-size BGRA frame to the actual VISE prompt build.
        // The host checks RGBA channels, alpha, native calls and sprite keys.
        let ptr = unsafe { GetProcAddress(mock,b"fixtureMotion\0".as_ptr()) };
        assert!(!ptr.is_null());
        let stat: extern "system" fn(u32)->u32 = unsafe { core::mem::transmute(ptr) };
        let mut sender = crate::motion::Motion::default();
        let mut frame = crate::vsrf::VsrfFrame {
            motion:true,width:960,height:540,seq:1,producer_running:true,
            bgra: [97u8,41,81,255].repeat(960*540),
        };
        let rect = ImageRect { x:960.,y:360.,width:3200.,height:720. };
        let stage = (5120.,1440.);
        let params = crate::gpu_tex::BlitParams { src_bgra: true, ..Default::default() };
        assert!(sender.show(100,&frame,rect,stage,params));
        assert_eq!(tick(0),0);
        assert_eq!((stat(0),stat(1)),(1,0));
        assert_eq!(tick(0),0);
        assert_eq!((stat(0),stat(1),stat(4)),(1,1,81));
        assert_eq!(stat(8),0.625f32.to_bits());
        frame.seq += 1;
        frame.bgra[2]=159;
        assert!(sender.show(133,&frame,rect,stage,params));
        assert_eq!(tick(0),0);
        assert_eq!(tick(0),0);
        assert_eq!((stat(0),stat(1),stat(4)),(2,3,159));
        sender.hide();
        assert_eq!(tick(0),0);
        assert_eq!(stat(1),3);
        drop(sender);
        assert!(tick(200)>0);
        unsafe { assert_ne!(FreeLibrary(simulated),0); assert_ne!(FreeLibrary(mock),0); }
    }
    #[test]
    fn original_house_in_reach_and_in_view() {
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
                assert!(tv_target::cached_tv_within_range(center,player,BIND_RANGE));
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
    fn seated_x_fallback_requires_neutral_and_a_single_app() {
        let mut prompt = Prompt::default();
        prompt.armed_at = 100;
        prompt.sample_x(115,pad::BTN_X,false);
        prompt.sample_x(400,pad::BTN_X,false);
        assert!(prompt.x_tap.is_none());
        prompt.sample_x(410,0,false);
        prompt.sample_x(420,pad::BTN_X,true);
        assert!(prompt.x_tap.is_none());
        prompt.sample_x(460,0,false);
        prompt.sample_x(470,pad::BTN_X,false);
        assert_eq!(prompt.x_tap,Some(470));
        prompt.hide();
        assert!(prompt.x_tap.is_none() && !prompt.x_ready);
        assert_eq!(resolve([true,false]),Some(App::Plex));
        assert_eq!(resolve([false,true]),Some(App::Digamma));
        assert_eq!(resolve([true,true]),None);
    }

    fn example(id: usize, model_hash: u64, world_center: Vec3, normal: Vec3) -> TvCandidate {
        TvCandidate {
            entity_ptr:id, pool_type:tv_target::POOL_OBJECT, model_hash, pos:world_center, world_center,
            world_extents:[1.25,0.17,0.77], screen_normal:normal, has_canonical_front:true,
            distance:2., drawable:id+10, shader_group:100, shader_count:7, has_emissive_companion:true,
            has_screen_glass_shader:true, companion:None, score:100.,
        }
    }

    #[test]
    fn rotated_hotel_and_other_panels_offer_both_apps_from_couch_and_standing() {
        let center=Vec3::new(123.0,-403.0,11.0);
        for n in [Vec3::new(1.,0.,0.),Vec3::new(-1.,0.,0.),Vec3::new(0.,1.,0.),
                  Vec3::new(0.,-1.,0.),Vec3::new(0.6,0.8,0.)] {
            for hash in [tv_target::MODEL_HOTEL_TV,tv_target::MODEL_JASON_LIVING_ROOM_TV,123] {
                let panel=example(1,hash,center,n);
                for distance in [1.4,5.2] {
                    let player=center+n*distance-Vec3::UP*0.65;
                    let camera=center+n*(distance+1.);
                    let aim=n * -1.;
                    for button in [[true,false],[false,true]] {
                        let target=choose([&panel].into_iter(),player,camera,aim,None,|_|true).unwrap();
                        assert!(same(&panel,target) && resolve(button).is_some());
                    }
                    assert!(choose([&panel].into_iter(),player,camera,n,None,|_|true).is_none());
                    assert!(choose([&panel].into_iter(),player,camera,aim,None,|_|false).is_none());
                    assert!(choose([&panel].into_iter(),player+Vec3::UP*4.,camera,aim,None,|_|true).is_none());
                }
            }
        }
    }

    #[test]
    fn living_room_actions_do_not_wait_for_discovery_but_require_a_live_match_to_launch() {
        let x = Vec3::new(1.,0.,0.);
        let screen = example(5,tv_target::MODEL_JASON_LIVING_ROOM_TV,TV,x);
        let other = example(6,screen.model_hash,TV+x*2.,x);
        for side in [-1.,1.] {
            for distance in [1.8,5.2] {
                let pos=TV+x*(side*distance)-Vec3::UP*0.6;
                let camera=TV+x*(side*(distance+1.));
                let aim=x * -side;
                let select=|| select_target(core::iter::empty(),pos,camera,aim,None,|_|false,|_|None).unwrap();
                let target=select();
                let scanned=select_target([&screen].into_iter(),pos,camera,aim,Some(&target),|_|true,|_|Some(true)).unwrap();
                assert!(scanned.matches(&target));
                assert!(target.panel(None,&[],|_|true,||None).is_none());
                assert!(select().panel(Some(&other),&[],|_|true,||Some(other.clone())).is_none());
                assert!(select().panel(Some(&screen),&[],|_|false,||Some(screen.clone())).is_none());
                assert!(same(&select().panel(None,&[],|_|true,||Some(screen.clone())).unwrap(),&screen));
                assert!(same(&select().panel(None,core::slice::from_ref(&screen),|_|true,||panic!()).unwrap(),&screen));
                assert!(select_target(core::iter::empty(),pos,camera,aim,None,|_|true,|_|Some(false)).is_none());
                assert!(select_target(core::iter::empty(),pos,camera,aim * -1.,None,|_|true,|_|None).is_none());
            }
        }
    }

    #[test]
    fn rotated_screen_needs_no_focus_camera_calibration_and_respects_wall_hits() {
        let x=Vec3::new(0.,1.,0.);
        let pos=Vec3::new(100.,20.,2.);
        let panel=example(1,tv_target::MODEL_HOTEL_TV,pos+x*5.,x);
        let select=|low,high| select_target([&panel].into_iter(),pos,pos,x,None,|_|true,
            |p| if p.z>pos.z { high } else { low });
        assert!(select(None,None).is_some());
        assert!(select(Some(false),Some(true)).is_some());
        assert!(select(Some(false),None).is_none());
        assert!(select(Some(false),Some(false)).is_none());
        assert!(select_target([&panel].into_iter(),pos,pos,x,None,|_|false,|_|Some(true)).is_none());
    }

    #[test]
    fn looking_between_identical_tvs_does_not_redirect_a_pending_press() {
        let x=Vec3::new(1.,0.,0.);
        let pos=Vec3::new(10.,16.,2.);
        let a=example(1,tv_target::MODEL_HOTEL_TV,pos+x*3.,x * -1.);
        let b=example(2,a.model_hash,pos+Vec3::new(2.,2.,0.),x * -1.);
        let mut lamp=example(3,45,pos+x,x);
        lamp.has_emissive_companion=false;
        let candidates=[&lamp,&a,&b];
        let selected=choose(candidates.into_iter(),pos,pos,x,None,|_|true).unwrap();
        assert!(same(&a,selected));
        let aim=Vec3::new(0.707,0.707,0.);
        let other=choose(candidates.into_iter(),pos,pos,aim,Some(selected),|_|true).unwrap();
        assert!(same(other,&b) && !same(selected,other));
        assert!(!same(&a,&example(1,a.model_hash,b.world_center,x)));
        assert!(same(choose(candidates.into_iter(),pos,pos,x,None,|c| c.entity_ptr!=1).unwrap(),&b));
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
