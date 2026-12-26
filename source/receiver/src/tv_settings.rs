// SPDX-License-Identifier: GPL-3.0-or-later
//! Shared TV controls displayed by Plex6 and Digamma on their TV textures.
use super::*;
use vsrf::{App, TvWords};

impl TvConfig {
    fn tv_values(&self) -> TvWords {
        [self.plex6_room_ev as u32, self.emissive_glow as u32, self.brightness as u32,
         self.resolution as u32, self.fps, self.pip as u32, self.pip_focus_zoom as u32,
         self.pip_behind_menu as u32, self.hide_back_of_tv as u32, self.auto_lock as u32,
         self.auto_power_on as u32, self.aspect as u32, self.crt_scanlines as u32]
    }

    fn apply_tv(&mut self, changes: TvWords) {
        for (index, word) in changes.into_iter().enumerate() {
            let Some(value) = word.checked_sub(1) else { continue };
            match (index, value) {
                (0, 0..=5) => self.plex6_room_ev = value as u8,
                (1, 0..=3) => self.emissive_glow = [EmissiveGlow::Off, EmissiveGlow::Soft,
                    EmissiveGlow::Vivid, EmissiveGlow::High][value as usize],
                (2, 50..=300) => self.brightness = value as u16,
                (3, 0..=2) => self.resolution = [Resolution::R360p, Resolution::R540p,
                    Resolution::R720p][value as usize],
                (4, _) if FPS_OPTIONS.contains(&value) => self.fps = value,
                (5, 0..=5) => self.pip = [PipMode::Off, PipMode::TopLeft, PipMode::TopRight,
                    PipMode::BottomLeft, PipMode::BottomRight, PipMode::Center][value as usize],
                (6, 0..=1) => self.pip_focus_zoom = value == 1,
                (7, 0..=2) => self.pip_behind_menu = [PipBehindMenu::Dimmed,
                    PipBehindMenu::Full, PipBehindMenu::Hide][value as usize],
                (8, 0..=1) => self.hide_back_of_tv = value == 1,
                (9, 0..=1) => self.auto_lock = value == 1,
                (10, 0..=1) => self.auto_power_on = value == 1,
                (11, 0..=4) => self.aspect = [AspectMode::AutoFit, AspectMode::Widescreen16x9,
                    AspectMode::Classic4x3, AspectMode::Cinema21x9, AspectMode::FillCrop][value as usize],
                (12, 0..=1) => self.crt_scanlines = value == 1,
                _ => {}
            }
        }
    }

    // Do not persist a temporary VSRF input, stream URL or capture window.
    fn save_tv(&self, g: &Game<'_>) -> Result<()> {
        let s = g.settings();
        s.set("plex6_room_ev", self.plex6_room_ev)?;
        s.set("emissive_glow", self.emissive_glow.key())?;
        s.set("brightness", self.brightness)?;
        s.set("resolution", self.resolution.key())?;
        s.set("fps", self.fps)?;
        s.set("pip", self.pip.key())?;
        s.set("pip_focus_zoom", self.pip_focus_zoom)?;
        s.set("pip_behind_menu", self.pip_behind_menu.key())?;
        s.set("hide_back_of_tv", self.hide_back_of_tv)?;
        s.set("auto_lock", self.auto_lock)?;
        s.set("auto_power_on", self.auto_power_on)?;
        s.set("aspect", self.aspect.key())?;
        s.set("crt_scanlines", self.crt_scanlines)?;
        s.save()
    }
}

impl TvState {
    pub(super) fn poll_tv_settings(&mut self, g: &Game<'_>, now: u64) {
        if !self.plex_active { return; }
        let plex = self.vsrf.app == App::Plex;
        // Only Plex6 used the retired menu. Digamma owns this word for Quit.
        if plex { let _ = self.vsrf.take_settings_request(); }
        let accept = (self.focus_mode || (plex && self.room.controls())) && self.tv_power
            && !self.own_menu_open && self.plex_pending.is_none()
            && !self.plex_remote.prompt.busy() && !any_viper_menu_open(now)
            && capture::is_game_foreground();
        let cfg = &mut self.cfg;
        let before = cfg.tv_values();
        self.vsrf.exchange_settings(before, accept, |changes| {
            cfg.apply_tv(changes);
            cfg.tv_values()
        });
        let after = cfg.tv_values();
        if before == after { return; }
        if self.cfg.save_tv(g).is_err() {
            let _ = g.notify("TV settings changed but could not be saved.");
        }
        if before[4] != after[4] {
            self.last_effective_cap_fps = 0;
            let (w, h) = self.cfg.resolution.dims();
            self.capturer.update_params(w, h, self.cfg.fps);
        }
        self.ensure_hdr_lut();
        if before[1] != after[1] {
            if self.cfg.emissive_glow.is_hdr() { let _ = self.surface.ensure_hdr(); }
            let front = self.active_tv_front_image();
            if let Some(b) = self.binding.as_mut() {
                if front != 0 { let _ = b.update_image_fast(front, true); }
            }
        }
        let params = self.current_blit_params(true);
        self.capturer.update_blit_params(params);
        self.picture_dirty = true;
        self.last_uploaded_gen = None;
        if before[5..7] != after[5..7] {
            let zoom = self.focus_mode && focus_uses_pip_zoom(self.cfg.pip, self.cfg.pip_focus_zoom);
            if self.focus_mode {
                self.hide_plex_picture(g);
                if zoom {
                    if let Some(cam) = self.focus_cam.take() {
                        let _ = g.stop_rendering_cameras(150);
                        cam.destroy();
                    }
                } else if self.focus_cam.is_none() {
                    self.apply_focus_camera(g, 250, true);
                }
            }
            self.pip_zoom_cur = if zoom { 1.0 } else { 0.0 };
            self.pip_zoom_target = self.pip_zoom_cur;
        }
        self.sync_pip_now(g, true, self.pip_zoom_cur);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn tv_wire_round_trip_and_validation() {
        let mut config = TvConfig::default();
        for values in [[5,3,300,2,60,5,1,2,1,1,1,4,1],
                       [0,0,50,0,15,0,0,0,0,0,0,0,0],
                       [2,1,120,1,24,3,1,1,1,0,1,1,0]] {
            config.apply_tv(values.map(|v| v+1));
            assert_eq!(config.tv_values(), values);
            config.apply_tv([6,4,49,3,23,6,2,3,2,2,2,5,2].map(|v| v+1));
            config.apply_tv([u32::MAX; 13]);
            config.apply_tv([0; 13]);
            assert_eq!(config.tv_values(), values);
        }
    }
}
