// SPDX-License-Identifier: GPL-3.0-or-later
//! The TV owns the feed, the remote borrows the controller and only a
//! deliberate camera toggle owns the view. None of those requires a new cast.
use super::*;

pub(super) const HOME_RADIUS: f32 = 30.0;
const CAMERA_REACH: f32 = 10.0;
const HANDOFF_MS: u64 = 450;
const TRANSPORT_MS: u64 = 3800;
const BROWSE_IDLE_MS: u64 = 30_000;

#[derive(Clone, Copy)]
pub(super) struct Panel {
    pub(super) center: Vec3,
    model: u64,
}

impl Panel {
    pub(super) const LIVING_ROOM: Self = Self {
        center: tv_target::JASON_TV_WORLD_CENTER,
        model: tv_target::MODEL_JASON_LIVING_ROOM_TV,
    };

    fn from(c: &TvCandidate) -> Self {
        Self {
            center: c.world_center,
            model: c.model_hash,
        }
    }
    pub(super) fn matches(&self, model: u64, center: Vec3) -> bool {
        self.model == model && self.center.distance(center) < 0.45
    }
}

#[derive(Default)]
pub(super) struct Room {
    pub(super) pin: Option<Panel>,
    remote: Option<Remote>,
    toggle: FocusExitDetector,
    pub(super) retry_after: u64,
}

struct Remote {
    last_action: u64,
    playing_since: Option<u64>,
    move_since: Option<u64>,
    transport: bool,
    esc_down: bool,
}

impl Remote {
    fn new(now: u64, playing: bool, esc_down: bool) -> Self {
        Self {
            last_action: now,
            playing_since: None,
            move_since: None,
            transport: playing,
            esc_down,
        }
    }
    fn walking(&mut self, now: u64, tilted: bool, bits: u16) -> bool {
        if !tilted || bits != 0 {
            self.move_since = None;
            return false;
        }
        now.saturating_sub(*self.move_since.get_or_insert(now)) >= 130
    }
    fn finished(&mut self, now: u64, mode: u32, bits: u16, esc: bool) -> bool {
        let quit = esc && !self.esc_down;
        self.esc_down = esc;
        if quit {
            return true;
        }
        if bits != 0 {
            self.last_action = now;
        }
        if mode != 1 {
            self.playing_since = None;
            if mode == 0 {
                self.transport = false;
            }
            return now.saturating_sub(self.last_action) >= BROWSE_IDLE_MS;
        }
        // The producer only sets mode 1 after a decoded frame. Keep the
        // remote through loading and seeking, then let the select button up.
        let start = *self.playing_since.get_or_insert(now);
        let idle = now.saturating_sub(self.last_action);
        now.saturating_sub(start) >= HANDOFF_MS
            && idle >= if self.transport { TRANSPORT_MS } else { 180 }
    }
}

impl Room {
    pub(super) fn controls(&self) -> bool {
        self.remote.is_some()
    }
    pub(super) fn set_panel(&mut self, c: &TvCandidate) {
        self.pin = Some(Panel::from(c));
        self.retry_after = 0;
    }
    pub(super) fn release(&mut self) {
        self.remote = None;
        self.toggle.arm(false, true);
    }
    fn camera_request(&mut self, now: u64, bits: u16, enabled: bool) -> bool {
        if !enabled || !self.controls() {
            self.toggle.arm(false, true);
            return false;
        }
        self.toggle.poll_buttons(false,bits,now,true) == FocusExitReason::PadChord
    }
}

pub(super) fn tilted(x: i16, y: i16) -> bool {
    x.unsigned_abs().max(y.unsigned_abs()) > 17000
}

impl TvState {
    // Use the TV camera on both first launch and explicit Watch selections.
    // A background frame alone must never switch the player's camera.
    pub(super) fn watch_plex(&mut self, g: &Game<'_>) {
        self.enter_focus(g);
        if self.digamma_active() {
            self.pause_watch.after_setup();
        }
        if self.focus_cam.is_none() && !focus_uses_pip_zoom(self.cfg.pip,self.cfg.pip_focus_zoom) {
            // The game may refuse to create a camera during a transition.
            // Never leave the player locked to an invisible close-up.
            viper::log!("Plex6: camera unavailable, using room controls");
            self.return_to_room(g);
            return;
        }
        let _ = g.notify(self.focus_hint());
    }

    pub(super) fn return_to_room(&mut self, g: &Game<'_>) {
        self.exit_focus(g);
        if self.digamma_active() {
            // Never retain a remote in the room: the handheld must pause and
            // the player must be able to use their phone and game controls.
            let _ = g.notify("Digamma paused  |  Select Play Digamma to resume");
            return;
        }
        self.focus_exit_grace_until_ms=0;
        self.focus_exit_grace_cap_ms=0;
        self.plex_remote.prompt.hide();
        let playing = self.vsrf.plex_stats().is_some_and(|s| s.mode == 1);
        let now = sys::now_ms();
        self.room.remote = Some(Remote::new(now, playing, win32::async_key_down(0x1b)));
        self.room.toggle.arm(false,true);
        self.own_menu_open = false;
        viper::log!("Plex6: room view, remote active");
        let _ = g.notify("Plex6  |  L3 for TV view  |  Left stick to walk away");
    }

    pub(super) fn put_away_remote(&mut self) {
        self.room.release();
        self.vsrf.release_plex_input(false);
        viper::log!("Plex6: game controls restored, TV stays on");
    }

    pub(super) fn room_tick(&mut self, g: &Game<'_>, now: u64) {
        if !self.plex_active {
            return;
        }
        let device = self.plex_remote.prompt.busy();
        let stats = self.vsrf.plex_stats();
        let missing = !self.tv_power || !self.has_locked_tv() || stats.is_none();
        // A phone overlay or lost TV must not leave behind a scripted camera.
        if self.focus_mode {
            let interrupted = self.digamma_active() &&
                (self.own_menu_open || any_viper_menu_open(now)
                    || !capture::is_game_foreground()
                    || self.pause_watch.update(read_game_timer_ms(g), now));
            if missing || device || interrupted {
                self.exit_focus(g);
                self.focus_exit_grace_until_ms = 0;
            }
            return;
        }
        // Playback alone must not claim any camera shortcut. A new Watch
        // Plex6 selection can explicitly give the remote control again.
        if !self.room.controls() { return; }
        let busy = device
            || missing
            || self.own_menu_open
            || self.focus_exit_grace_until_ms != 0
            || self.plex_pending.is_some()
            || any_viper_menu_open(now)
            || !self.recovery.is_foreground()
            || self.pause_watch.update(read_game_timer_ms(g), now);
        if busy {
            if self.room.controls() {
                self.put_away_remote();
            } else {
                self.room.release();
            }
            return;
        }
        let (bits, moving) = read_plex_pad(now);
        // Check the world only on the release edge, never every frame.
        if self.room.camera_request(now, bits, !moving)
            && capture::is_game_foreground()
                && !g.is_aiming()
                && !viper_rt::engine::cutscene_camera_active()
                && remote::on_foot(g).is_some_and(|p| self.near_target(p, CAMERA_REACH)) {
            self.watch_plex(g);
            return;
        }
        if let Some(remote) = &mut self.room.remote {
            let mode = stats.map_or(0, |s| s.mode);
            if remote.walking(now, moving, bits)
                || remote.finished(now, mode, bits, win32::async_key_down(0x1b))
            {
                self.put_away_remote();
            } else {
                // Limit capture to explicit browsing. The game camera is never
                // moved here. No recurring suppression occurs in room playback.
                let _ = controls::disable_all_for(g, 150);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn browsing_yields_to_intentional_movement_but_not_drift_or_a_stick_click() {
        let mut r = Remote::new(0, false, false);
        assert!(!tilted(500, -2300));
        assert!(tilted(i16::MIN, 0));
        assert!(!r.walking(0, true, 0));
        assert!(!r.walking(55, false, 0));
        assert!(!r.walking(80, true, 0));
        assert!(!r.walking(211, true, FOCUS_EXIT_CHORD_MASK));
        assert!(!r.walking(233, true, 0));
        assert!(r.walking(363, true, 0));
    }
    #[test]
    fn play_hands_back_controls_after_first_frame_and_button_release() {
        let mut r = Remote::new(50, false, false);
        assert!(!r.finished(1200, 0, pad::BTN_A, false));
        assert!(!r.finished(6000, 2, 0, false));
        assert!(!r.finished(6500, 1, 0, false));
        assert!(!r.finished(7050, 1, pad::BTN_A, false));
        assert!(r.finished(7250, 1, 0, false));
        let mut room = Room::default();
        room.remote = Some(r);
        room.release();
        assert!(!room.controls());
        assert!(!room.camera_request(7251, 0, true));
    }
    #[test]
    fn reopen_remote_keeps_transport_through_seeking_and_pause() {
        let mut r = Remote::new(500, true, false);
        assert!(!r.finished(900, 1, 0, false));
        assert!(!r.finished(1400, 1, pad::BTN_DPAD_RIGHT, false));
        assert!(!r.finished(1600, 2, 0, false));
        assert!(!r.finished(1800, 1, 0, false));
        assert!(!r.finished(5100, 1, 0, false));
        assert!(r.finished(5300, 1, 0, false));
        assert!(Remote::new(100, false, false).finished(30100, 0, 0, false));
        assert!(Remote::new(100, false, false).finished(101, 0, 0, true));
    }
    #[test]
    fn l3_click_switches_once_and_does_not_carry_through_a_phone() {
        let mut r = Room::default();
        let click=pad::BTN_LEFT_THUMB;
        assert!(!r.camera_request(1,click,true));
        assert!(!r.camera_request(60,0,true));
        r.remote=Some(Remote::new(100,true,false));
        assert!(!r.camera_request(100,click,true)); // held on entry
        assert!(!r.camera_request(120,0,true));
        assert!(!r.camera_request(160,click,true));
        assert!(r.camera_request(190,0,true));
        assert!(!r.camera_request(225,0,true));
        assert!(!r.camera_request(260,click,true));
        r.release();
        assert!(!r.camera_request(280,0,true));
        r.remote=Some(Remote::new(300,true,false));
        assert!(!r.camera_request(300,0,true));
        assert!(!r.camera_request(320,click,false));
        assert!(!r.camera_request(360,click,true));
        assert!(!r.camera_request(395,0,true));
        assert!(!r.camera_request(410,click,true));
        assert!(!r.camera_request(1070,click,true));
        assert!(r.camera_request(1150,0,true));
    }
    #[test]
    fn l3_rejects_chords_view_and_triggers_and_preserves_other_sources() {
        let mut d=FocusExitDetector::default();
        let l3=pad::BTN_LEFT_THUMB;
        let mixed=plex_pad_sample(pad::PadState {buttons:l3, right_trigger:255, ..Default::default()}).0;
        for conflict in [pad::BTN_BACK, FOCUS_EXIT_CHORD_MASK, l3|pad::BTN_DPAD_DOWN, mixed] {
            for (i,bits) in [0,l3,conflict,l3,0,conflict,0].into_iter().enumerate() {
                assert_eq!(d.poll_buttons(false,bits,40*i as u64,true),FocusExitReason::None);
            }
        }
        d.arm(false,true);
        assert_eq!(d.poll_buttons(false,l3,500,true),FocusExitReason::None);
        assert_eq!(d.poll_buttons(false,0,540,true),FocusExitReason::None);
        assert_eq!(d.poll_buttons(false,l3,560,true),FocusExitReason::None);
        assert_eq!(d.poll_buttons(false,0,610,true),FocusExitReason::PadChord);
        assert_eq!(d.poll_buttons(false,0,700,true),FocusExitReason::None);
        assert_eq!(d.poll_buttons(true,0,750,true),FocusExitReason::EscapeKey);
        d.arm(false,false);
        assert_eq!(d.poll_buttons(false,l3,12000,false),FocusExitReason::None);
        assert_eq!(d.poll_buttons(false,l3,13000,false),FocusExitReason::None);
        assert_eq!(d.poll_buttons(false,FOCUS_EXIT_CHORD_MASK,14000,false),FocusExitReason::None);
        assert_eq!(d.poll_buttons(false,FOCUS_EXIT_CHORD_MASK,14650,false),FocusExitReason::PadChord);
    }
    #[test]
    fn walking_to_another_tv_does_not_retarget_the_stream() {
        let center = tv_target::JASON_TV_WORLD_CENTER;
        let panel = Panel {
            center,
            model: tv_target::MODEL_JASON_LIVING_ROOM_TV,
        };
        assert!(panel.matches(panel.model, center + Vec3::UP * 0.1));
        assert!(!panel.matches(panel.model, center + Vec3::UP * 3.0));
        assert!(!panel.matches(tv_target::MODEL_HOTEL_TV, center));
        assert!(HOME_RADIUS > TV_ACTIVE_MAX_DIST_M);
    }
}
