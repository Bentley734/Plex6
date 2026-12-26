// SPDX-License-Identifier: GPL-3.0-or-later
// Plex6 edition, 2026-12-26. The companion runs separately and owns the VSRF file.
use super::*;
use super::companion::Launch;
use super::vsrf::Origin;

const NO_TV: &str = "Face a nearby TV, then select Watch Plex again.";
const BUSY:&str="Another source owns the TV feed. Close that player or use VSRF Stream.";
const TIMED_OUT:&str="Plex6 didn't connect. Check the player window, then select Watch Plex again.";
const WAIT_MS:u64=15_000;

#[derive(Clone,Copy,PartialEq)]
pub(super) enum Entry { Menu, Prompt }

pub(super) struct Pending {
    native:bool,
    started:u64,
    next:u64,
    previous:TvSource,
    powered:bool,
    child:Option<companion::Child>,
    broadcast:remote::Broadcast,
}
impl Pending {
    fn cancelled(&self,source:TvSource,power:bool,focus:bool,esc:bool)->bool {
        self.previous!=source || self.powered!=power || focus || esc
    }
}

fn frame_ready(connected: bool, frame: &VsrfFrame) -> bool {
    connected && frame.producer_running && frame.seq != 0 && !frame.bgra.is_empty()
}

impl TvState {
    fn drop_plex_mapping(&mut self) {
        self.room=room::Room::default();
        self.plex_active = false;
        self.vsrf.disconnect();
        self.vsrf_frame = VsrfFrame::default();
        self.last_vsrf_seq = 0;
        self.last_uploaded_gen = None;
        self.picture_dirty = true;
    }

    pub(super) fn release_plex(&mut self) {
        self.cancel_plex_start();
        if self.plex_active {
            self.drop_plex_mapping();
        }
    }

    pub(super) fn cancel_plex_start(&mut self) {
        if self.plex_pending.take().is_some() && !self.plex_active &&
            !(self.tv_power && self.cfg.source==TvSource::Vsrf) {
            self.drop_plex_mapping();
        }
    }

    // The on-screen menu and the native TV prompt share the startup path.
    // Probe the existing video reader without capturing input or changing a live channel.
    pub(super) fn open_plex(&mut self, g: &Game<'_>) -> bool {
        self.begin_plex(g,Entry::Menu)
    }
    pub(super) fn begin_plex(&mut self, g: &Game<'_>,entry:Entry) -> bool {
        let native=entry==Entry::Prompt;
        let remote=entry!=Entry::Menu;
        if self.plex_pending.is_some() {return true;}
        if self.plex_remote.prompt.busy() {return false;}
        if self.focus_mode {
            let _ = g.notify(self.focus_hint());
            return false;
        }
        if !Self::is_in_world(g) {
            if !remote {let _ = g.notify(NO_TV);}
            return false;
        }
        self.plex_remote.prompt.hide();
        // Re-enter the TV camera without a second cast or power interaction.
        if self.plex_active && self.tv_power && self.cfg.source==TvSource::Vsrf
            && self.vsrf.plex_stats().is_some() && self.has_locked_tv() {
            if native && !self.find_jason(g) {return false;}
            self.watch_plex(g);
            return true;
        }
        let found=if native {self.find_jason(g)} else {self.find_plex_tv(g,remote)};
        if !found {
            let _ = g.notify(NO_TV);
            return false;
        }
        let now=sys::now_ms();
        let mut origin=self.vsrf.origin(now,true);
        if origin==Origin::Other {
            if !(self.tv_power && self.cfg.source==TvSource::Vsrf){self.drop_plex_mapping();}
            let _=g.notify(BUSY);return false;
        }
        if origin==Origin::Stopped { self.drop_plex_mapping(); origin=Origin::Absent; }
        let child=match companion::request(origin==Origin::Absent) {
            Launch::Existing => None,
            Launch::Started(handle) => Some(handle),
            _ if origin==Origin::Plex6 => None,
            Launch::Missing => {let _=g.notify("Plex6.exe is missing. Reinstall the Plex6 companion.");return false;}
            Launch::Busy => {let _=g.notify(BUSY);return false;}
            Launch::WrongRunner => {let _=g.notify("Automatic startup needs the installed Vodka Continued runner.");return false;}
            Launch::Failed => {let _=g.notify("Windows could not start Plex6. Check its installation.");return false;}
        };
        let _=g.notify("Opening Plex6…");
        self.plex_pending=Some(Pending {native,started:now,next:now,previous:self.cfg.source,powered:self.tv_power,child,broadcast:remote::Broadcast::default()});
        true
    }

    // Keep ticking even when power was off. Never block waiting for the
    // companion, and only capture controls after an actual Plex6 frame.
    pub(super) fn tick_plex_start(&mut self,g:&Game<'_>) {
        let now=sys::now_ms();
        let Some(p)=self.plex_pending.as_mut() else {return;};
        p.broadcast.tick_release(now);
        if self.plex_remote.prompt.busy() || p.cancelled(self.cfg.source,self.tv_power,self.focus_mode,win32::async_key_down(0x1b)) {
            self.cancel_plex_start();return;
        }
        if now<p.next {return;}
        p.next=now.saturating_add(60);
        let elapsed=now.saturating_sub(p.started);
        let ended=p.child.as_ref().is_some_and(companion::Child::exited);
        let native=p.native;
        if elapsed>=WAIT_MS || !Self::is_in_world(g) || (native && !native_prompt::nearby(g)) {
            self.cancel_plex_start();
            let _=g.notify(if elapsed>=WAIT_MS {TIMED_OUT} else {NO_TV});return;
        }
        match self.read_plex_frame(now) {
            Origin::Other => {self.cancel_plex_start();let _=g.notify(BUSY);}
            Origin::Plex6 => {
                let eligible=self.can_use_remote(g,now);
                let Some(p)=self.plex_pending.as_mut() else {return;};
                if !p.broadcast.ready(g,now,elapsed,eligible) {return;}
                let handled=p.broadcast.handled;
                self.plex_pending=None;
                self.activate_plex(g,handled,native);
            }
            _ if ended && elapsed>=1500 => {
                self.cancel_plex_start();let _=g.notify("Plex6 closed during startup. Select Watch Plex to retry.");
            }
            _ => {}
        }
    }

    fn read_plex_frame(&mut self, now:u64)->Origin {
        match self.vsrf.origin(now,false) {
            Origin::Plex6 => {},
            other => return other,
        }
        let (width,height)=self.cfg.resolution.dims();
        if self.vsrf.poll(now,width,height,true,false,self.last_vsrf_seq,&mut self.vsrf_frame){
            self.last_vsrf_seq=self.vsrf_frame.seq;
        }
        if frame_ready(self.vsrf.is_connected(),&self.vsrf_frame) {Origin::Plex6}
        else {Origin::Absent}
    }

    fn activate_plex(&mut self, g:&Game<'_>,handled:bool,native:bool)->bool {
        // Switch directly before waking the TV. Cycling sources can start window
        // capture. Keep the user's saved source for the next game session.
        let previous = self.cfg.source;
        let powered = self.tv_power;
        self.cfg.source = TvSource::Vsrf;
        if native {
            if !self.bind_jason(g) {
                self.cfg.source=previous;
                if previous!=TvSource::Vsrf {self.drop_plex_mapping();}
                let _=g.notify(NO_TV);
                return false;
            }
        } else {
            self.bind_near_remote(g);
        }
        if !powered {
            self.set_power(g, true);
        }
        // Keep a manual lock when possible. Otherwise use the receiver's own
        // conservative TV matching to avoid selecting unrelated props.
        if !self.has_locked_tv() {
            self.auto_lock_best_nearby(g);
        }
        if !self.has_locked_tv() {
            self.cfg.source = previous;
            if !powered {
                self.set_power(g, false);
            }
            if previous != TvSource::Vsrf {
                self.drop_plex_mapping();
            }
            let _ = g.notify(NO_TV);
            return false;
        }
        self.plex_active = true;
        self.picture_dirty = true;
        if let Some(binding)=&self.binding {self.room.set_panel(&binding.candidate);}
        self.watch_plex(g);
        if !handled {viper::log!("Plex6: broadcast unchanged, no confirmed TV power prompt");}
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use viper::menu::RowKind;

    #[test]
    fn tv_menu_blocks_r2_and_ignores_delayed_device_select() {
        use pad::{PadState, BTN_A};
        let idle = PadState {connected:true, ..PadState::default()};
        let select = PadState {buttons:BTN_A, ..idle};
        for value in 31..=255 {
            let r2 = PadState {right_trigger:value, ..select};
            assert!(viper::menu::tv_input(r2, select, None).1);
            assert!(viper::menu::tv_input(idle, select, Some(r2)).1);
            assert!(viper::menu::tv_input(PadState::default(), r2, Some(r2)).1);
        }
        assert_eq!(viper::menu::tv_input(idle, select, None), (idle, false));
        assert_eq!(viper::menu::tv_input(select, idle, None), (select, false));
        assert_eq!(viper::menu::tv_input(PadState::default(), select, None), (select, false));
    }

    #[test]
    fn exposure_picker_starts_at_saved_ev_and_does_not_cycle_on_select() {
        for ev in 0..=5 {
            let state = Rc::new(RefCell::new(TvState::new(TvConfig {
                plex6_room_ev: ev, ..TvConfig::default()
            })));
            let tv = TvMenu(state);
            let picture = tv.picture_page();
            assert!(matches!(picture.rows[12].kind, RowKind::Submenu));
            let page = tv.exposure_page();
            assert_eq!(page.rows.len(), 6);
            assert_eq!(page.selected(), ev as usize);
            assert_eq!(page.rows[page.selected()].label, format!("+{ev} EV"));
            assert_eq!(tv.0.borrow().cfg.plex6_room_ev, ev);
        }
    }

    #[test]
    fn plex_is_first_and_existing_actions_keep_their_order() {
        let state = Rc::new(RefCell::new(TvState::new(TvConfig::default())));
        let page = TvMenu(state).main_page();
        assert_eq!(page.id, PAGE_MAIN);
        assert_eq!(page.rows.len(), 11);
        assert!(matches!(page.rows[0].kind, RowKind::Action));
        for (index, label) in [
            "Plex6  /  Watch Plex", "TV Power", "Focus / Emulator Pass-Through", "Video Source",
            "Lock Nearest / Aimed TV", "Screen Shader Slot", "Window & Emulator Capture",
            "Local Media & Broadcast Channels", "TV Target & Safehouses",
            "Picture, PiP & Performance", "Restore Vanilla TV",
        ].iter().enumerate() {
            assert_eq!(page.rows[index].label, *label);
        }
    }

    #[test]
    fn missing_stopped_or_unpublished_sources_do_not_get_controls() {
        let mut frame = VsrfFrame::default();
        assert!(!frame_ready(true, &frame));
        frame.producer_running = true;
        assert!(!frame_ready(true, &frame));
        frame.seq = 1;
        assert!(!frame_ready(true, &frame));
        frame.bgra = vec![20, 30, 40, 255];
        assert!(!frame_ready(false, &frame));
        assert!(frame_ready(true, &frame));
        frame.producer_running = false;
        assert!(!frame_ready(true, &frame));
    }

    #[test]
    fn closing_plex_forgets_frames_but_leaves_generic_vsrf_alone() {
        let mut s = TvState::new(TvConfig::default());
        s.last_vsrf_seq = 52;
        s.vsrf_frame.bgra = vec![1, 2, 3, 255];
        s.release_plex();
        assert_eq!(s.last_vsrf_seq, 52);
        assert_eq!(s.vsrf_frame.bgra.len(), 4);
        s.plex_active = true;
        s.release_plex();
        assert!(!s.plex_active);
        assert_eq!(s.last_vsrf_seq, 0);
        assert!(s.vsrf_frame.bgra.is_empty());
    }

    #[test]
    fn pending_launch_is_cancelled_by_a_new_viewer_choice() {
        let mut s=TvState::new(TvConfig::default());
        let src=s.cfg.source;
        let p=Pending{native:false,started:100, next:100, previous:src,powered:false,child:None,broadcast:remote::Broadcast::default()};
        assert!(!p.cancelled(src,false,false,false));
        assert!(p.cancelled(src.next(),false,false,false));
        assert!(p.cancelled(src,true,false,false));
        assert!(p.cancelled(src,false,true,false));
        assert!(p.cancelled(src,false,false,true));
        s.plex_pending=Some(p);
        s.cancel_plex_start();
        assert!(s.plex_pending.is_none());
        assert_eq!(s.cfg.source,src);
        assert!(!s.tv_power && !s.focus_mode);
    }

    // Run only from the isolated test helper. The marker and synthetic settings
    // below prevent this test from launching a real user's player.
    #[test]
    #[ignore]
    fn launch_real_player_in_scratch_profile() {
        extern crate std;
        use std::{time::{Duration,Instant},thread::sleep,fs};
        let fixture=std::env::current_exe().unwrap();
        let folder=fixture.parent().unwrap();
        let parent=folder.parent().unwrap();
        assert_eq!(folder.file_name().unwrap(),"vodka-continued");
        assert_eq!(std::path::PathBuf::from(std::env::var_os("LOCALAPPDATA").unwrap()),parent);
        assert_eq!(fs::read(parent.join("Plex6").join("link.v1")).unwrap(),b"isolated-test");
        assert!(parent.file_name().unwrap().to_string_lossy().starts_with("plex6-fixture-"));
        assert_eq!(companion::runner_dir().unwrap(),folder.to_str().unwrap());
        assert_ne!(std::env::current_dir().unwrap(),folder);
        let mut s=TvState::new(TvConfig::default());
        let path=folder.join("tv_surface.shm");
        let mode=std::env::var("PLEX6_TEST_MODE").unwrap();
        if mode=="busy" {
            assert!(matches!(companion::request(true), Launch::Busy));
            return;
        }
        if mode=="missing" {
            assert!(matches!(companion::request(true), Launch::Missing));
            return;
        }
        if parent.join("Plex6").join("Plex6Prompt.exe").is_file() {
            let guard=companion::inspect_prompt().expect("read-only helper must start");
            let started=Instant::now();
            while !guard.exited() && started.elapsed()<Duration::from_secs(6) {
                sleep(Duration::from_millis(25));
            }
            assert_eq!(guard.result(),Some(0));
        }
        let child=match companion::request(true) {
            Launch::Started(handle) => handle,
            _=>panic!("Did not start a new Plex6 companion"),
        };
        let clock=Instant::now();
        loop {
            assert!(!child.exited(),"Companion closed before publishing");
            if s.read_plex_frame(5000+clock.elapsed().as_millis() as u64)==Origin::Plex6 {break;}
            assert!(clock.elapsed().as_secs()<12,"No frame from the companion");
            sleep(Duration::from_millis(60));
        }
        assert_eq!((s.vsrf_frame.width,s.vsrf_frame.height),(960,540));
        assert!(s.vsrf_frame.bgra.chunks_exact(4).any(|p|p[0]>100));
        assert!(!s.focus_mode && !s.tv_power);
        // Keep the real isolated companion connected without claiming the
        // controller for longer than its three-second disconnect window.
        let first=s.last_vsrf_seq;
        let idle=Instant::now();
        while idle.elapsed()<Duration::from_millis(3400) {
            assert_eq!(s.read_plex_frame(5000+clock.elapsed().as_millis() as u64),Origin::Plex6);
            sleep(Duration::from_millis(100));
        }
        assert!(s.last_vsrf_seq>first && !child.exited() && !s.focus_mode);
        assert!(matches!(companion::request(false),Launch::Existing));
        assert!(matches!(companion::request(true),Launch::Existing));
        // Let the counterpart see the reader before leaving this TV.
        sleep(Duration::from_millis(150));
        s.drop_plex_mapping();
        assert!(!child.exited());
        assert!(matches!(companion::request(false),Launch::Existing));
        assert_eq!(s.read_plex_frame(8000+clock.elapsed().as_millis() as u64),Origin::Plex6);
        s.drop_plex_mapping();
        assert!(path.exists());
        assert!(!child.exited());
    }
}
