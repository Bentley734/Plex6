// Focused TV picture. SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use viper::camera::CameraView;
use viper::textures::ImageRect;
use vsrf::PlexStats;
use tv_target::{is_raycast_occluded, project_tv_front_screen_sized, stabilize_projected_rect,
                MODEL_JASON_LIVING_ROOM_TV};

// Both apps stay on the TV material throughout the camera blend. Only the
// measured living-room mesh needs a square texture with a padded upper area.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(super) enum NativePanel {
    Off,
    Rectangular,
    Square,
}

impl NativePanel {
    pub(super) fn active(self) -> bool { self != Self::Off }
}

#[derive(Default)]
pub(super) struct Picture {
    eligible_at: u64,
    last_rect: Option<ImageRect>,
    check_at: u64,
    clear: bool,
    playback: Option<PlaybackWindow>,
    settle_at: Option<u64>,
}

// Only compare counters within an uninterrupted interval of active playback.
// Ticks include calls which found no new frame or failed to upload one.
struct PlaybackWindow {
    started: u64,
    first: PlexStats,
    ticks: u32,
    native: u32,
    last_seq: Option<u64>,
}

#[derive(Debug, PartialEq)]
struct Rates {
    ticks: f32,
    produced: f32,
    presented: f32,
    native: f32,
}

pub(super) fn needs_video_ticks(stats: Option<PlexStats>, bound: bool, pip: bool) -> bool {
    (bound || pip) && stats.is_some_and(|s| s.mode == 1)
}

// Check the previous companion's viewport conversions in regression tests.
#[cfg(test)]
fn pack_rect(r: ImageRect, (sw, sh): (f32, f32)) -> u64 {
    if ![r.x, r.y, r.width, r.height, sw, sh].iter().all(|v| v.is_finite())
        || sw <= 0.0 || sh <= 0.0 || r.x < 0.0 || r.y < 0.0
        || r.width <= 0.0 || r.height <= 0.0 || r.x + r.width > sw || r.y + r.height > sh {
        return 0;
    }
    let unit = |value: f32, extent: f32| (value as f64 * 65535.0 / extent as f64 + 0.5) as u64;
    let w = unit(r.width, sw);
    let h = unit(r.height, sh);
    if w == 0 || h == 0 { return 0; }
    unit(r.x, sw) | (unit(r.y, sh) << 16) | (w << 32) | (h << 48)
}

impl Picture {
    // Digamma publishes a static menu only once per input. After a quiet
    // interval, fill the other half of the TV's double buffer as well.
    // A newer frame supersedes this one before any extra work is done.
    pub(super) fn settle_due(&self, now: u64) -> bool {
        self.settle_at.is_some_and(|at| now >= at)
    }

    pub(super) fn panel_uploaded(&mut self, now: u64, new_digamma_frame: bool) {
        self.settle_at = new_digamma_frame.then(|| now.saturating_add(75));
    }

    pub(super) fn arm(&mut self, now: u64, blend: u32) {
        // Switching camera does not invalidate a pending static menu upload.
        *self = Self {
            eligible_at: now.saturating_add(blend as u64 + 140),
            settle_at: self.settle_at,
            ..Self::default()
        };
    }

    fn observe(&mut self, now: u64, stats: Option<PlexStats>, seq: Option<u64>) -> Option<Rates> {
        let Some(stats) = stats.filter(|s| s.mode == 1) else {
            self.playback = None;
            return None;
        };
        let Some(window) = self.playback.as_mut() else {
            self.playback = Some(PlaybackWindow {
                started: now, first: stats, ticks: 0, native: 0, last_seq: seq,
            });
            return None;
        };
        window.ticks += 1;
        if seq.is_some() && seq != window.last_seq {
            window.native += 1;
            window.last_seq = seq;
        }
        let dt = now.saturating_sub(window.started);
        if dt < 10_000 { return None; }
        let rate = |count: u32| count as f32 * 1000.0 / dt as f32;
        let result = Rates {
            ticks: rate(window.ticks),
            produced: rate(stats.produced.wrapping_sub(window.first.produced)),
            presented: rate(stats.presented.wrapping_sub(window.first.presented)),
            native: rate(window.native),
        };
        window.started = now;
        window.first = stats;
        window.ticks = 0;
        window.native = 0;
        Some(result)
    }

    pub(super) fn sample(&mut self, now: u64, stats: Option<PlexStats>, seq: Option<u64>) {
        if let Some(rates) = self.observe(now, stats, seq) {
            viper::log!(
                "Plex6 playback: {:.1} receiver ticks/s, {:.1} produced/s, {:.1} native uploads/s, neutral picture={}, external layer {:.1}/s",
                rates.ticks, rates.produced, rates.native, self.last_rect.is_some(), rates.presented
            );
        }
    }

    fn sightline(&mut self, now: u64, check: impl FnOnce() -> bool) -> bool {
        if now >= self.check_at {
            self.check_at = now.saturating_add(180);
            self.clear = check();
        }
        self.clear
    }

    fn hidden(&mut self) {
        self.last_rect = None;
        // Keep a negative raycast cached through its deadline.
        if self.clear {
            self.check_at = 0;
            self.clear = false;
        }
    }
}

impl TvState {
    pub(super) fn native_panel(&self) -> NativePanel {
        self.locked_tv_candidate().map_or(NativePanel::Off, |c| self.panel_for(c))
    }

    fn panel_for(&self, c: &TvCandidate) -> NativePanel {
        if !self.plex_active || self.cfg.source != TvSource::Vsrf || !c.is_confirmed_tv() {
            NativePanel::Off
        } else if c.model_hash == MODEL_JASON_LIVING_ROOM_TV {
            NativePanel::Square
        } else {
            NativePanel::Rectangular
        }
    }

    fn room_tag(&self, panel: NativePanel) -> u32 {
        if !panel.active() { return 0; }
        // Changing TV meshes must also refresh a paused frame at the same EV.
        (1 << 22) | ((self.cfg.plex6_room_ev as u32) << 23)
            | (((panel == NativePanel::Square) as u32) << 26)
    }

    pub(super) fn plex_picture(&self) -> bool {
        self.plex_active && self.cfg.source == TvSource::Vsrf
            && self.cfg.plex6_neutral
    }

    pub(super) fn use_phone_picture(&self) -> bool {
        self.overlay_for_panel(self.native_panel())
    }

    // The depth-tested material stays live, including during transitions.
    // Only a focused, running emulator can request a second post-TAA pass.
    pub(super) fn motion_for_panel(&self, panel: NativePanel) -> bool {
        self.digamma_active() && self.vsrf_frame.motion && self.focus_mode
            && self.cfg.source == TvSource::Vsrf && self.cfg.pip == PipMode::Off && panel.active()
    }

    fn overlay_for_panel(&self, panel: NativePanel) -> bool {
        // A HUD rectangle cannot be partially obscured by objects in the
        // room. Let the game's depth buffer resolve the entire screen.
        self.focus_mode && self.plex_picture() && !panel.active() && !self.digamma_active()
    }

    pub(super) fn glow_tag(&self, panel: NativePanel) -> u32 {
        ((self.cfg.emissive_glow as u32) << 16)
            | ((self.overlay_for_panel(panel) as u32) << 20)
            | ((self.plex_picture() as u32) << 21)
            | self.room_tag(panel)
    }

    pub(super) fn hide_plex_picture(&mut self, g: &Game<'_>) {
        self.motion.hide();
        self.vsrf.publish_plex_rect(0);
        self.plex_picture.hidden();
        self.surface.hide_world_screen(g);
    }

    // A small post-lighting layer exactly over the screen, never a full-screen
    // player. Do not draw it during a camera transition, a menu or free roam.
    pub(super) fn sync_plex_picture(&mut self, g: &Game<'_>, now: u64, cam: CameraView) {
        let ready = self.last_uploaded_gen.is_some_and(|(source, seq, _, generation)| {
            source == TvSource::Vsrf.index() as u8 && seq != 0 && generation == self.surface.generation()
        });
        let motion = self.motion_for_panel(self.native_panel());
        if !ready || !(self.use_phone_picture() || motion) || self.cfg.pip != PipMode::Off
            || self.focus_cam.is_none() || self.plex_picture.eligible_at == 0
            || now < self.plex_picture.eligible_at
        {
            self.hide_plex_picture(g);
            return;
        }
        let stage = if motion { self.motion.size(current_ui_stage_size()) } else { current_ui_stage_size() };
        let Some(rect) = self.plex_rect(g, now, cam, stage) else {
            self.hide_plex_picture(g);
            return;
        };
        if motion {
            // VISE, like the phone renderer, takes opaque RGBA and draws it
            // on the script thread. A missing plugin leaves the TV intact.
            let params = self.current_blit_params(true);
            if self.motion.show(now, &self.vsrf_frame, rect, stage, params) {
                if self.plex_picture.last_rect.is_none() {
                    viper::log!("Digamma TV: sending focused game to VISE at {:.0}x{:.0}",rect.width,rect.height);
                }
                self.plex_picture.last_rect = Some(rect);
            }
            return;
        }
        if self.plex_picture.last_rect != Some(rect) || !self.surface.world_screen_visible() {
            // Wait for the UI texture dictionary to become ready before caching
            // the rectangle. Frame changes then only swap the existing texture.
            if self.surface.sync_world_screen(g, Some(rect)).is_err() || !self.surface.world_screen_visible() {
                self.hide_plex_picture(g);
                return;
            }
            if self.plex_picture.last_rect.is_none() {
                viper::log!("Plex6: neutral screen active in TV focus");
            }
            self.plex_picture.last_rect = Some(rect);
        }
        // 0.2.8 uses VIper for both the native screen and its neutral copy.
        // A nonzero rectangle would also start 0.2.7's Windows layer on top.
        self.vsrf.publish_plex_rect(0);
    }

    fn plex_rect(&mut self, g: &Game<'_>, now: u64, cam: CameraView, stage: (f32, f32)) -> Option<ImageRect> {
        let binding = self.binding.as_ref()?;
        let c = &binding.candidate;
        if !c.is_confirmed_tv() || binding.is_backface_blanked() {return None;}
        let rect = focus_panel(cam, c.world_center, self.resolved_front_normal,
            c.width_m(), c.height_m(), c.model_hash, stage)?;
        let motion = self.motion_for_panel(self.panel_for(c));
        let normal = self.resolved_front_normal;
        let state = &mut self.plex_picture;
        let clear = state.sightline(now, || {
            if motion {
                return panel_visible(c, normal, |point| {
                    g.raycast(cam.position, point, Hits::MAP | Hits::OBJECTS | Hits::PEDS, None)
                        .is_ok_and(|hit| hit.is_none_or(|h| {
                            at_panel(c, h.entity.map(|e| e.address()), h.position.distance(point))
                        }))
                });
            }
            g.raycast(cam.position, c.world_center,
                Hits::MAP | Hits::OBJECTS | Hits::PEDS, None).is_ok_and(|hit| {
                    !is_raycast_occluded(cam.position, c.world_center, hit.map(|h| h.position))
                })
        });
        if motion && !clear && state.last_rect.is_some() {
            viper::log!("Digamma TV: foreground obstruction, staying on the TV material");
        }
        clear.then(|| stabilize_projected_rect(state.last_rect, rect))
    }
}

fn at_panel(c: &TvCandidate, entity: Option<usize>, distance: f32) -> bool {
    if let Some(ptr) = entity {
        return ptr == c.entity_ptr
            || c.companion.as_ref().is_some_and(|s| s.entity_ptr == ptr)
            || distance < 0.035;
    }
    // Static collision can be the front of the cabinet itself. The target
    // plane is 2 cm ahead of its centre. Keep a small tolerance for the glass.
    let depth = c.depth_m() * 0.5 - tv_target::TV_FRONT_PLANE_OFFSET_M;
    distance < (depth + 0.035).clamp(0.035, 0.12)
}

// A single ray through the centre misses table props along the bottom.
// Probe the whole projected surface, bottom first, stopping on any obstruction.
fn panel_visible(c: &TvCandidate, normal: Vec3, mut clear: impl FnMut(Vec3) -> bool) -> bool {
    let (_, [tl, tr, bl, br]) = tv_target::tv_front_bezel_corners(
        c.world_center, normal, c.width_m(), c.height_m());
    for y in [0.99, 0.78, 0.5, 0.25, 0.02] {
        let left = tl + (bl - tl) * y;
        let right = tr + (br - tr) * y;
        for x in [0.5, 0.25, 0.75, 0.04, 0.96] {
            if !clear(left + (right - left) * x) { return false; }
        }
    }
    true
}

fn focus_panel(cam: CameraView, center: Vec3, normal: Vec3, width: f32, height: f32,
               model: u64, stage: (f32, f32)) -> Option<ImageRect> {
    let (sw, sh) = stage;
    if !cam.position.is_finite() || !cam.rotation.pitch.is_finite() || !cam.rotation.yaw.is_finite()
        || !cam.rotation.roll.is_finite() || cam.rotation.roll.abs() > 1.0 || !cam.fov.is_finite()
        || !sw.is_finite() || !sh.is_finite() || sw < 320.0 || sh < 240.0 {return None;}
    let to_eye = Vec3::new(cam.position.x-center.x, cam.position.y-center.y, cam.position.z-center.z);
    let distance = cam.position.distance(center);
    if distance < 0.85 || distance > 1.9 || to_eye.dot(normal) < 0.995 * distance {return None;}
    let mut r = project_tv_front_screen_sized(cam, center, normal, width, height, sw, sh, false)?;
    let cx = r.x + 0.5*r.width;
    let cy = r.y + 0.5*r.height;
    if (cx-0.5*sw).abs() > 0.025*sh || (cy-0.5*sh).abs() > 0.09*sh {return None;}
    if model == MODEL_JASON_LIVING_ROOM_TV {
        // The common estimator insets 8% horizontally and 16% vertically
        // for a generic cabinet. The supplied 2560x720 Jason view shows the
        // inner glass at about x=840..1720, y=89..560. Project the full
        // canvas to those edges, retaining its top lift above the stand.
        // Anchor the centre to the model rather than shifting the copy left.
        let w = r.width / 0.92;
        let h = r.height * 1.034;
        r.x = cx - w * 0.5;
        r.y = cy - h * (0.5 + 0.028);
        r.width = w;
        r.height = h;
    }
    if r.x < 0.0 || r.y < 0.0 || r.x+r.width > sw || r.y+r.height > sh {return None;}
    Some(r)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rect_encoding_uses_nearest_full_stage_units_and_zero_for_hidden() {
        let r = ImageRect { x: 240., y: 270., width: 960., height: 810. };
        let stage = (1920., 1080.);
        assert_eq!(pack_rect(r, stage), 0xbfff_8000_4000_2000);
        assert_eq!(pack_rect(r, (0., 1080.)), 0);
        assert_eq!(pack_rect(r, (1920., f32::INFINITY)), 0);
        for invalid in [
            ImageRect { x: -1., ..r }, ImageRect { width: 0., ..r },
            ImageRect { x: 1000., ..r }, ImageRect { y: 271., ..r },
            ImageRect { height: f32::NAN, ..r },
        ] {
            assert_eq!(pack_rect(invalid, stage), 0);
        }
    }

    #[test]
    fn companion_fits_the_same_jason_panel_for_wide_and_normal_stages() {
        let c = tv_target::JASON_TV_WORLD_CENTER;
        let eye = Vec3::new(c.x-1.225, c.y, c.z);
        let cam = CameraView { position: eye, rotation: math::look_rotation(eye, c), fov: 46.0 };
        for stage in [(2560., 720.), (5120., 1440.), (1920., 1080.)] {
            let panel = focus_panel(cam, c, Vec3::new(-1., 0., 0.), 1.25, 0.77,
                MODEL_JASON_LIVING_ROOM_TV, stage).unwrap();
            let packed = pack_rect(stabilize_projected_rect(None, panel), stage);
            let field = |shift: u32| ((packed >> shift) & 65535) as f32 / 65535.;
            // Windows client is 5120 x 1440 even if the UI is 1920 x 1080.
            let height = field(48) * 1440.;
            let width = field(32)*stage.0*1440./stage.1;
            let x = 2560. + (field(0) - 0.5) / field(32) * width;
            assert!((height - panel.height * 1440. / stage.1).abs() < 1.1);
            assert!((x + width * 0.5 - 2560.).abs() < 2.);
            assert!((field(16) * 1440. - panel.y * 1440. / stage.1).abs() < 1.1);
        }
    }

    #[test]
    fn only_running_video_on_a_bound_surface_requests_frame_ticks() {
        let active = PlexStats { mode: 1, ..PlexStats::default() };
        assert!(needs_video_ticks(Some(active), true, false));
        assert!(needs_video_ticks(Some(active), false, true));
        assert!(!needs_video_ticks(Some(active), false, false));
        assert!(!needs_video_ticks(None, true, true));
        for mode in [0, 2, u32::MAX] {
            assert!(!needs_video_ticks(Some(PlexStats { mode, ..active }), true, false));
        }
    }

    #[test]
    fn paused_video_and_game_menu_reset_rate_windows() {
        let mut p = Picture::default();
        let playing = PlexStats { presented: 2, produced: 3, mode: 1 };
        for inactive in [None, Some(PlexStats::default()), Some(PlexStats { mode: 2, ..playing })] {
            assert!(p.observe(100, Some(playing), Some(4)).is_none());
            assert!(p.observe(9_100, inactive, None).is_none());
            assert!(p.observe(11_100, Some(playing), Some(17)).is_none());
            assert_eq!(p.observe(21_100, Some(playing), None),
                Some(Rates { ticks: 0.1, produced: 0., presented: 0., native: 0. }));
            p.arm(0, 200);
        }
    }

    #[test]
    fn playback_counts_distinct_native_frames_and_fast_frames_independently() {
        let mut p = Picture::default();
        let initial = u32::MAX - 60;
        for i in 0u32..=40 {
            let s = PlexStats {
                presented: initial.wrapping_add(i * 5),
                produced: initial.wrapping_add(i * 15 / 2),
                mode: 1,
            };
            let result = p.observe(i as u64 * 250, Some(s), Some(u64::from(i / 2)));
            if i < 40 { assert!(result.is_none()); }
            else { assert_eq!(result, Some(Rates { ticks: 4., produced: 30., presented: 20., native: 2. })); }
        }
    }

    #[test]
    fn an_obstruction_keeps_its_raycast_deadline_even_when_the_screen_is_hidden() {
        let mut p = Picture::default();
        assert!(!p.sightline(50, || false));
        p.hidden();
        assert!(!p.sightline(229, || panic!("repeated raycast")));
        assert!(p.sightline(230, || true));
        p.hidden();
        assert!(!p.sightline(231, || false));
    }

    #[test]
    fn unbound_plex_keeps_the_previous_picture_settings() {
        let mut tv = TvState::new(TvConfig::default());
        tv.cfg.source = TvSource::Vsrf;
        tv.focus_mode = true;
        assert!(!tv.use_phone_picture());
        let generic = tv.glow_tag(NativePanel::Off);
        tv.plex_active = true;
        assert!(tv.use_phone_picture());
        assert!(tv.active_hdr_lut().is_none());
        let camera = (3, 21, tv.glow_tag(NativePanel::Off), 1);
        tv.focus_mode = false;
        assert!(!tv.use_phone_picture());
        let room = (3, 21, tv.glow_tag(NativePanel::Off), 1);
        assert_ne!(room.2, generic);
        assert!(should_upload_frame_gen(Some(camera), room, false));
        assert!(should_upload_frame_gen(Some(room), camera, false));
        assert!(!should_upload_frame_gen(Some(room), room, false));
        assert_eq!(tv.tv_lut(), &gpu_tex::build_plex_room_lut(EmissiveGlow::Vivid));
        tv.cfg.brightness = 150;
        tv.cfg.emissive_glow = EmissiveGlow::Soft;
        tv.ensure_hdr_lut();
        assert_eq!(tv.tv_lut(), &gpu_tex::build_plex_room_lut(EmissiveGlow::Soft));
        tv.cfg.source = TvSource::Media;
        assert_eq!(tv.tv_lut(), &build_hdr_fp16_lut(EmissiveGlow::Soft, 150));
        tv.cfg.source = TvSource::Vsrf;
        tv.focus_mode = true;
        tv.cfg.plex6_neutral = false;
        assert!(!tv.use_phone_picture());
        assert_eq!(tv.tv_lut(), &build_hdr_fp16_lut(EmissiveGlow::Soft, 150));
    }

    #[test]
    fn full_canvas_matches_the_glass_edges_at_normal_and_ultrawide_resolutions() {
        let c = tv_target::JASON_TV_WORLD_CENTER;
        let p = Vec3::new(c.x-1.225, c.y, c.z);
        let cam = CameraView{ position:p, rotation:math::look_rotation(p,c), fov:46.0 };
        let n = Vec3::new(-1.0,0.0,0.0);
        for (sw,sh) in [(2560.0,720.0),(5120.0,1440.0),(1920.0,1080.0)] {
            let r = focus_panel(cam,c,n,1.25,0.77,MODEL_JASON_LIVING_ROOM_TV,(sw,sh)).unwrap();
            let pixel=sh/720.0;
            assert!((r.x-sw*0.5+440.*pixel).abs()<2.*pixel);
            assert!((r.x+r.width-sw*0.5-440.*pixel).abs()<2.*pixel);
            assert!((r.y-89.*pixel).abs()<2.*pixel);
            assert!((r.y+r.height-560.*pixel).abs()<2.*pixel);
        }
        assert!(focus_panel(cam,c,Vec3::new(1.0,0.0,0.0),1.25,0.77,0,(2560.,720.)).is_none());
        let off = Vec3::new(c.x-1.1,c.y+0.5,c.z);
        let angled = CameraView{position:off, rotation:math::look_rotation(off,c), fov:46.0};
        assert!(focus_panel(angled,c,n,1.25,0.77,0,(2560.,720.)).is_none());
    }

    fn test_panel(model_hash: u64, center: Vec3) -> TvCandidate {
        TvCandidate {
            model_hash, pos: center, world_center: center, world_extents: [1.25, 0.19, 0.77],
            screen_normal: Vec3::new(0., 1., 0.), has_canonical_front: true,
            entity_ptr: 0, pool_type: tv_target::POOL_OBJECT, drawable: 0, shader_group: 0,
            shader_count: 7, distance: 2.0, has_emissive_companion: true,
            has_screen_glass_shader: true, companion: None, score: 0.,
        }
    }

    #[test]
    fn foreground_props_suppress_motion_pass_even_with_a_clear_centre() {
        let c = test_panel(MODEL_JASON_LIVING_ROOM_TV, Vec3::new(0.,0.,1.));
        assert!(at_panel(&c, None, 0.08));
        assert!(at_panel(&c, Some(c.entity_ptr), 0.15));
        assert!(!at_panel(&c, Some(123), 0.08));
        assert!(!at_panel(&c, None, 0.15));
        assert!(panel_visible(&c, c.screen_normal, |_| true));
        assert!(!panel_visible(&c, c.screen_normal, |p| !(p.z < 0.8 && p.x < -0.2)));
        assert!(!panel_visible(&c, c.screen_normal, |_| false));
    }

    #[test]
    fn post_taa_pass_is_limited_to_focused_digamma_gameplay() {
        let mut tv = TvState::new(TvConfig::default());
        tv.cfg.source = TvSource::Vsrf;
        tv.cfg.pip = PipMode::Off;
        tv.plex_active = true;
        tv.vsrf.app = vsrf::App::Digamma;
        tv.focus_mode = true;
        assert!(!tv.motion_for_panel(NativePanel::Square));
        tv.vsrf_frame.motion = true;
        assert!(tv.motion_for_panel(NativePanel::Square));
        assert!(tv.motion_for_panel(NativePanel::Rectangular));
        assert!(!tv.motion_for_panel(NativePanel::Off));
        tv.focus_mode = false;
        assert!(!tv.motion_for_panel(NativePanel::Square));
        tv.focus_mode = true;
        tv.vsrf.app = vsrf::App::Plex;
        assert!(!tv.motion_for_panel(NativePanel::Square));
    }

    #[test]
    fn native_mapping_follows_the_mesh_and_exposure_follows_both_apps() {
        let mut tv = TvState::new(TvConfig::default());
        let home = test_panel(MODEL_JASON_LIVING_ROOM_TV, tv_target::JASON_TV_WORLD_CENTER);
        let elsewhere = Vec3::new(2001., 1589., 26.);
        let repeated = test_panel(MODEL_JASON_LIVING_ROOM_TV, elsewhere);
        let hotel = test_panel(tv_target::MODEL_HOTEL_TV, elsewhere);
        let generic = test_panel(0x1234, elsewhere);
        tv.cfg.source = TvSource::Vsrf;
        assert_eq!(tv.panel_for(&home), NativePanel::Off);
        tv.plex_active = true;
        let unconfirmed = TvCandidate { has_emissive_companion: false, ..generic.clone() };
        assert_eq!(tv.panel_for(&unconfirmed), NativePanel::Off);
        assert_eq!(tv.cfg.plex6_room_ev, 4);
        let neutral = tv.plex_room_lut;
        let frame = |s: &TvState, c: &TvCandidate| (3, 66, s.glow_tag(s.panel_for(c)), 2);
        let room = frame(&tv, &home);
        let rectangular = frame(&tv, &hotel);
        assert!(should_upload_frame_gen(Some(room), rectangular, false));
        tv.cfg.plex6_room_ev = 5;
        tv.ensure_hdr_lut();
        assert!(should_upload_frame_gen(Some(room), frame(&tv, &home), false));
        assert!(should_upload_frame_gen(Some(rectangular), frame(&tv, &hotel), false));
        assert_eq!(tv.plex_room_lut, neutral);
        assert!(tv.panel_lut[128] > neutral[128]);
        for app in [vsrf::App::Plex, vsrf::App::Digamma] {
            tv.vsrf.app = app;
            for (c, expected) in [
                (&home, NativePanel::Square), (&repeated, NativePanel::Square),
                (&hotel, NativePanel::Rectangular), (&generic, NativePanel::Rectangular),
            ] {
                tv.focus_mode = false;
                let paused = frame(&tv, c);
                for focus in [false, true] {
                    tv.focus_mode = focus;
                    let panel = tv.panel_for(c);
                    assert_eq!(panel, expected);
                    assert!(!tv.overlay_for_panel(panel));
                    assert_eq!(tv.lut_for_panel(panel), &tv.panel_lut);
                    assert_eq!(frame(&tv, c), paused);
                }
            }
        }
        tv.cfg.plex6_room_ev = 0;
        tv.ensure_hdr_lut();
        assert_eq!(tv.panel_lut, neutral);
        tv.focus_mode = false;
        tv.cfg.source = TvSource::Channel;
        assert_eq!(tv.panel_for(&home), NativePanel::Off);
        assert_eq!(tv.panel_for(&hotel), NativePanel::Off);
    }

    #[test]
    fn static_selection_reaches_both_buffers_once_and_video_never_waits() {
        let mut p = Picture::default();
        let mut buffers = [0; 2];
        let mut front = 0;
        for seq in 1..=8 {
            let t = seq * 200;
            assert!(!p.settle_due(t));
            front ^= 1;
            buffers[front] = seq;
            p.panel_uploaded(t, true);
            p.arm(t + 10, 200);
            assert!(!p.settle_due(t + 50));
            assert!(p.settle_due(t + 75));
            front ^= 1;
            buffers[front] = seq;
            p.panel_uploaded(t + 75, false);
            assert_eq!(buffers, [seq; 2]);
            assert!(!p.settle_due(t + 160));
        }
        for t in (2000..4000).step_by(34) {
            assert!(!p.settle_due(t));
            p.panel_uploaded(t, true);
        }
        p.panel_uploaded(4000, false);
        assert!(!p.settle_due(5000));
    }

    #[test]
    fn room_and_focus_preserve_every_corner_of_the_plex6_canvas() {
        let mut tv=TvState::new(TvConfig::default());
        tv.plex_active=true;
        tv.cfg.source=TvSource::Vsrf;
        for focus in [false,true] {
            tv.focus_mode=focus;
            let params=tv.current_blit_params(true);
            for (w,h) in [(960,540),(1280,720),(1920,1080)] {
                let rects=gpu_tex::compute_aspect_rects(1280,720,w,h,params.aspect);
                assert_eq!(rects,(0,0,w,h,0,0,1280,720));
            }
            let mut frame=vec![0u8;16*9*4];
            for (i,c) in [0,15,128,143].into_iter().enumerate(){frame[c*4+2]=i as u8+1;}
            let mut out=vec![0u8;32*18*4];
            gpu_tex::blit_frame_rgba(&frame,16,9,64,&mut out,32,18,128,params);
            for (i,c) in [0,31,544,575].into_iter().enumerate(){assert_eq!(out[c*4],i as u8+1);}
        }
    }

    #[test]
    fn netsix_pixel_order_matches_tv_with_no_channel_or_gamma_bias() {
        let mut tv = TvState::new(TvConfig::default());
        tv.plex_active = true;
        tv.focus_mode = true;
        tv.cfg.source = TvSource::Vsrf;
        let src: [u8; 16] = [8,8,8,0, 11,64,224,255, 128,128,128,1, 255,255,255,0];
        let mut out = [0u8; 16];
        gpu_tex::blit_frame_rgba(&src,2,2,8,&mut out,2,2,8,tv.current_blit_params(true));
        assert_eq!(out,[8,8,8,255, 224,64,11,255, 128,128,128,255, 255,255,255,255]);
    }
}
