// Plex6 TV remote. SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use core::ffi::c_void;
use core::mem::size_of;

const NEAR:f32=4.0;
const REACH:f32=3.4;
const TURN_OFF:u32=10;

#[derive(Default)]
pub(super) struct Shortcut {
    pub(super) prompt:native_prompt::Prompt,
    next:u64,
    pub(super) settings_until: u64,
}

impl TvState {
    pub(super) fn poll_plex_prompt(&mut self,g:&Game<'_>) {
        let now=sys::now_ms();
        if now<self.plex_remote.next {return;}
        self.plex_remote.next=now.saturating_add(45);
        let blocked=self.focus_mode || self.room.controls() || self.plex_remote.prompt.busy()
            || self.plex_pending.is_some() ||
            self.focus_exit_grace_until_ms!=0 || self.own_menu_open;
        let other_tv=self.locked_tv_candidate().is_some_and(|c| !native_prompt::jason(c.model_hash,c.world_center));
        if self.plex_remote.prompt.poll(g,now,blocked || other_tv) {
            viper::log!("Plex6: native Watch Plex6 selected");
            self.begin_plex(g,plex::Entry::Prompt);
        }
    }

    // A request is consumed even if the remote just lost ownership. Never
    // defer a press across a camera change, phone session or pause.
    pub(super) fn poll_tv_settings(&mut self, g: &Game<'_>, now: u64) {
        if !self.plex_active || !self.vsrf.take_settings_request() { return; }
        if !(self.focus_mode || self.room.controls()) || !self.tv_power
            || self.own_menu_open || self.plex_pending.is_some()
            || self.plex_remote.prompt.busy() || any_viper_menu_open(now)
            || !capture::is_game_foreground() { return; }
        if self.focus_mode { self.exit_focus(g); }
        if self.room.controls() { self.put_away_remote(); }
        self.plex_remote.prompt.hide();
        self.plex_remote.settings_until = now.saturating_add(750);
        g.open_menu();
    }

    // The native option is specific to Jason's TV. A previous lock elsewhere
    // or a different model in the same room must not redirect a selection.
    pub(super) fn find_jason(&mut self,g:&Game<'_>)->bool {
        if !native_prompt::nearby(g) {return false;}
        if let Some(c)=self.locked_tv_candidate() {
            return native_prompt::jason(c.model_hash,c.world_center);
        }
        if self.scan_candidates_within(g,native_prompt::JASON_BIND_RANGE+1.0)==0 {return false;}
        self.candidates.retain(|c|native_prompt::jason(c.model_hash,c.world_center));
        !self.candidates.is_empty()
    }
    pub(super) fn bind_jason(&mut self,g:&Game<'_>)->bool {
        if !native_prompt::nearby(g) {return false;}
        if let Some(c)=self.locked_tv_candidate() {
            return native_prompt::jason(c.model_hash,c.world_center);
        }
        let Some(pos)=on_foot(g) else {return false;};
        let Some((i,c))=self.candidates.iter().enumerate()
            .filter(|(_,c)|native_prompt::jason(c.model_hash,c.world_center))
            .find_map(|(i,c)|try_revalidate_cached_tv(c,pos,native_prompt::JASON_BIND_RANGE).map(|f|(i,f))) else {return false;};
        if !native_prompt::jason(c.model_hash,c.world_center) {return false;}
        self.cand_cursor=i;
        self.manual_lock=false;
        self.bind_candidate(g,c)
    }
    pub(super) fn near_target(&self,p:Vec3,limit:f32)->bool {
        if let Some(c)=self.locked_tv_candidate() {return in_range(c,p,limit);}
        self.candidates.iter().any(|c|in_range(c,p,limit))
    }
    pub(super) fn remote_in_reach(&self,g:&Game<'_>)->bool {
        on_foot(g).is_some_and(|p|self.near_target(p,NEAR))
    }
    pub(super) fn find_plex_tv(&mut self,g:&Game<'_>,remote:bool)->bool {
        if self.has_locked_tv() {return !remote || self.remote_in_reach(g);}
        if let Some(p)=on_foot(g) {
            // Scan the room first. The extra metre accounts for prop origins
            // offset from screen centres. The full menu scan remains available.
            if remote || tv_target::cached_tv_within_range(tv_target::JASON_TV_WORLD_CENTER,p,NEAR) {
                if self.scan_candidates_within(g,NEAR+1.0)>0 && self.near_target(p,NEAR) {
                    return true;
                }
            }
        }
        !remote && self.refresh_candidates(g)>0
    }
    // Revalidate the specific panel after launch. A second full world scan
    // can stall the game for several seconds on busy interiors.
    pub(super) fn bind_near_remote(&mut self,g:&Game<'_>) {
        if self.has_locked_tv() {return;}
        let Some(pos)=on_foot(g) else {return;};
        if let Some((i,fresh))=self.candidates.iter().enumerate()
            .filter(|(_,c)|in_range(c,pos,NEAR))
            .find_map(|(i,c)|try_revalidate_cached_tv(c,pos,NEAR).map(|f|(i,f))) {
            self.cand_cursor=i;
            self.manual_lock=false;
            if self.bind_candidate(g,fresh) {return;}
        }
        if self.refresh_candidates(g)==0 {return;}
        if let Some(i)=self.candidates.iter().position(|c|in_range(c,pos,NEAR)) {
            self.cand_cursor=i;
            self.manual_lock=false;
            self.bind_candidate(g,self.candidates[i].clone());
        }
    }
    // Only a visible interaction for the TV in reach is eligible. Never force
    // a key at a distant prop, in a vehicle or while navigating another menu.
    pub(super) fn can_use_remote(&self,g:&Game<'_>,now:u64)->bool {
        !self.own_menu_open && !self.plex_remote.prompt.busy() && !any_viper_menu_open(now) && capture::is_game_foreground()
            && on_foot(g).is_some_and(|pos|self.near_target(pos,REACH))
    }
}
fn in_range(c:&TvCandidate,p:Vec3,limit:f32)->bool {
    c.is_confirmed_tv() && tv_target::cached_tv_within_range(c.world_center,p,limit)
}
pub(super) fn on_foot(g:&Game<'_>)->Option<Vec3> {
    let player=g.player().ok()?;
    if player.vehicle().ok()?.is_some() {return None;}
    player.position().ok().filter(|p|is_valid_world_pos(*p))
}

// The user's Vodka controller config maps the TV's Y action to F.
// The read-only helper checks that mapping as well as the English TV prompt.
// Only this one action exists, with no configurable input or command string.
type Send=unsafe extern "system" fn(u32,*const KeyEvent,i32)->u32;
#[repr(C)]
struct KeyEvent {
    kind:u32, align:u32, key:u16, scan:u16, flags:u32, time:u32, pad:u32, extra:usize, tail:u64,
}
const _:()=assert!(size_of::<KeyEvent>()==40);
fn key_event(up:bool)->KeyEvent {
    KeyEvent {kind:1,align:0,key:0x46,scan:0x21,flags:if up{2}else{0},time:0,pad:0,extra:0,tail:0}
}

struct Tap(Send);
impl Tap {
    fn start()->Option<Self>{
        if [0x46,0x10,0x11,0x12,0x5b,0x5c].into_iter().any(win32::async_key_down) {return None;}
        unsafe {
            // The shared window capture code treats unavailable foreground
            // APIs as visible. A TV input must fail closed in that case.
            win32::resolve_proc("user32.dll","GetForegroundWindow")?;
            win32::resolve_proc("user32.dll","GetWindowThreadProcessId")?;
            let p=win32::resolve_proc("user32.dll","SendInput")?;
            let send=core::mem::transmute::<*const c_void,Send>(p);
            if !capture::is_game_foreground() {return None;}
            (send(1,&key_event(false),40)==1).then(||Self(send))
        }
    }
}
impl Drop for Tap {
    fn drop(&mut self) {
        // Also runs on cancellation and mod unload, even if the game lost focus.
        unsafe {(self.0)(1,&key_event(true),40);}
    }
}

fn authorized(code:u32,eligible:bool,bits:u16,age:u64)->bool {
    code==TURN_OFF && eligible && bits==0 && age<3500
}
enum Phase {
    Wait, Inspect(companion::Child,u64), Pressed(Tap,u64), Settle(u64), Done
}
pub(super) struct Broadcast {
    phase:Phase,
    pause:GamePauseWatch,
    last_tick:u64,
    first_frame:Option<u64>,
    pub(super) handled:bool,
}
impl Default for Broadcast {
    fn default()->Self { Self{phase:Phase::Wait,pause:GamePauseWatch::default(),last_tick:0,first_frame:None,handled:false} }
}

impl Broadcast {
    // Do not wait for a fresh video frame to release a tap. A stalled feed,
    // a menu cancellation and shutdown must all leave the binding released.
    pub(super) fn tick_release(&mut self, now:u64) {
        if let Phase::Pressed(_,start)=self.phase {
            if now.saturating_sub(start)>=150 || !capture::is_game_foreground() {
                self.phase=Phase::Settle(now);
            }
        }
    }

    // Called only after a real frame is available and before taking controller
    // focus. A negative, ambiguous, stale or missing prompt never toggles power.
    pub(super) fn ready(&mut self,g:&Game<'_>,now:u64,elapsed:u64,eligible:bool)->bool {
        let gap=now.saturating_sub(self.last_tick);
        self.last_tick=now;
        let safe=eligible && !self.pause.update(read_game_timer_ms(g),now);
        match &self.phase {
            Phase::Wait=>{
                let waiting=now.saturating_sub(*self.first_frame.get_or_insert(now));
                // Allow the menu to disappear and the opening gesture to be released.
                if elapsed<220 {return false;}
                let bits=read_focus_pad_buttons(now);
                if bits!=0 {
                    if waiting<1900 {return false;}
                    self.phase=Phase::Done;
                    return true;
                }
                if !safe {
                    if waiting<850 {return false;}
                    self.phase=Phase::Done;
                    return true;
                }
                if let Some(child)=companion::inspect_prompt() {
                    self.phase=Phase::Inspect(child,now);
                    return false;
                }
            }
            Phase::Inspect(child,start)=>{
                let age=now.saturating_sub(*start);
                // A manual interaction during capture invalidates its result.
                let bits=read_focus_pad_buttons(now);
                if safe && gap<350 && age<3500 && bits==0 && !win32::async_key_down(0x46) {
                    let Some(code)=child.result() else {return false;};
                    self.handled=code==11; // TURN ON means already off.
                    if authorized(code,safe,bits,age) {
                        if let Some(tap)=Tap::start() {
                            self.handled=true;
                            self.phase=Phase::Pressed(tap,now);
                            viper::log!("Plex6: TV Turn Off prompt confirmed, requesting broadcast off");
                            return false;
                        }
                    }
                    viper::log!("Plex6: TV prompt result {code}, no power input");
                }
            }
            Phase::Pressed(_key,_)=>{
                if safe {return false;}
                self.phase=Phase::Settle(now);
                return false;
            }
            Phase::Settle(start) if now.saturating_sub(*start)<440=>return false,
            _=>{}
        }
        self.phase=Phase::Done;
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn no_blind_tv_toggle() {
        for code in [0,1,9,11,259,u32::MAX] {assert!(!authorized(code,true,0,55));}
        assert!(!authorized(10,false,0,10));
        assert!(!authorized(10,true,pad::BTN_Y,100));
        assert!(!authorized(10,true,0,3500));
        assert!(authorized(10,true,0,300));
        assert_eq!(key_event(false).key,0x46);
        assert_eq!(key_event(true).flags,2);
    }
    #[test]
    fn only_interact_within_reach_of_tv() {
        let c=tv_target::JASON_TV_WORLD_CENTER;
        assert!(tv_target::cached_tv_within_range(c,c,REACH));
        assert!(!tv_target::cached_tv_within_range(c,Vec3::new(c.x+4.0,c.y,c.z),REACH));
    }
    #[test]
    fn release_does_not_depend_on_another_video_frame() {
        use core::sync::atomic::{AtomicU32,Ordering};
        static RELEASES:AtomicU32=AtomicU32::new(0);
        unsafe extern "system" fn record(n:u32,e:*const KeyEvent,len:i32)->u32 {
            if n==1 && len==40 && (*e).flags==2 && (*e).key==0x46 {
                RELEASES.fetch_add(1,Ordering::Relaxed);
            }
            1
        }
        let mut b=Broadcast::default();
        b.phase=Phase::Pressed(Tap(record),50);
        b.tick_release(200);
        b.tick_release(210);
        assert_eq!(RELEASES.load(Ordering::Relaxed),1);
        b.phase=Phase::Pressed(Tap(record),220);
        drop(b);
        assert_eq!(RELEASES.load(Ordering::Relaxed),2);
    }
}
