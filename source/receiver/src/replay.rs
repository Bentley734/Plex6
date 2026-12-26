// Plex6 native path replay. No game, credentials, GPU or server required.
// SPDX-License-Identifier: GPL-3.0-or-later
extern crate std;
use super::*;
use crate::{gpu_tex, picture, should_upload_frame_gen, TvConfig};
use alloc::vec;
use viper::VideoReplay;

#[test]
fn queued_input_survives_handoffs_and_idle_recovers() {
    let mut gate = VideoReplay::new(1);
    assert!(gate.step(1, 100, true, vec![]).0);
    assert_eq!(gate.step(2, 103, true, vec![5]), (false, vec![]));
    assert_eq!(gate.step(3, 108, true, vec![5, 7]), (true, vec![5, 7]));
    // Expiry restores the normal 500 ms policy, as does an explicit stop.
    assert!(!gate.step(4, 359, true, vec![1]).0);
    assert_eq!(gate.step(3, 360, false, vec![]), (true, vec![1]));
    assert!(!gate.step(5, 392, false, vec![2]).0);
    assert_eq!(gate.step(5, 861, false, vec![]), (true, vec![2]));
}

// Model clock advances one game job per step. Publish an opaque numbered
// frame, exchanging the middle slot as the Plex6.exe VSRF writer does.
fn run(video_hz: u64, job_hz: u64, workers: u64, fast: bool, size: (usize, usize)) -> u64 {
    let (w, h) = size;
    let bytes = w * h * 4;
    let slot_bytes = (bytes + 4095) & !4095;
    let mut storage = vec![0u64; (HEADER_SIZE + 3 * slot_bytes) / 8];
    let mem = unsafe {
        core::slice::from_raw_parts_mut(storage.as_mut_ptr().cast::<u8>(), storage.len() * 8)
    };
    let header = VsrfHeader {
        version: VSRF_VERSION, region_size: mem.len() as u64,
        max_width: w as u32, max_height: h as u32, buffers_offset: HEADER_SIZE as u64, slot_bytes,
    };
    mem[OFF_PLEX6..OFF_PLEX6+4].copy_from_slice(&PLEX6_TAG.to_le_bytes());
    mem[OFF_PRODUCER_STATE] = 1;
    mem[OFF_VIDEO_MODE] = 1;
    mem[OFF_MIDDLE] = 1;
    let mut back = 2;
    let mut clock = VideoReplay::new(1);
    let mut frame = VsrfFrame::default();
    let mut front = 0;
    let mut screens = [vec![0u8; bytes], vec![0u8; bytes]];
    let lut = gpu_tex::build_room_exposure(gpu_tex::EmissiveGlow::Vivid, TvConfig::default().plex6_room_ev);
    let mut panels = [vec![0u64; w*w], vec![0u64; w*w]];
    let mut glass = Vec::new();
    let mut last = None;
    let mut written = 0u64;
    let mut flips = 0;
    let mut params = TvConfig::default().blit_params(true, false);
    params.brightness_pct = 100;
    params.crt_scanlines = false;
    for step in 0..job_hz * 10 {
        let now = 1000 + 1000 * step / job_hz;
        let expected = 1 + step * video_hz / job_hz;
        while written < expected {
            written += 1;
            let slot = OFF_SLOTS + back * SLOT_STRIDE;
            mem[slot..slot+4].copy_from_slice(&(w as u32).to_le_bytes());
            mem[slot+4..slot+8].copy_from_slice(&(h as u32).to_le_bytes());
            mem[slot+24..slot+32].copy_from_slice(&written.to_le_bytes());
            let start = HEADER_SIZE + back * slot_bytes;
            for at in [start, start + bytes - 4] {
                mem[at..at+4].copy_from_slice(&[written as u8, (written >> 8) as u8, 139, 255]);
            }
            back = (core::mem::replace(&mut mem[OFF_MIDDLE], back as u8 | 4) & 3) as usize;
        }
        let stats = unsafe { read_plex_stats(mem.as_mut_ptr()) };
        let active = fast && picture::needs_video_ticks(stats, true, false);
        if !clock.step(1 + (step % workers) as u32, now, active, vec![]).0 { continue; }
        // Start with room playback, toggle the camera on for two seconds,
        // then return the controller without a VSRF disconnect.
        let camera = (4000..6000).contains(&now);
        let fresh = unsafe {
            poll_vsrf_region(mem.as_mut_ptr(), &header, now, w as u32, h as u32, true, camera, frame.seq, &mut frame)
        };
        assert_eq!(mem[OFF_FOCUSED],u8::from(camera));
        assert_eq!(mem[OFF_VISIBLE],1);
        assert_eq!(mem[OFF_CONSUMER_HB..OFF_CONSUMER_HB+8],now.to_le_bytes());
        let generation = (3, frame.seq, 0, 1);
        assert_eq!(fresh, should_upload_frame_gen(last, generation, false));
        if !fresh { continue; }
        assert_eq!(frame.seq, expected);
        let next = front ^ 1;
        gpu_tex::blit_frame_rgba(&frame.bgra, w as u32, h as u32, w*4,
            &mut screens[next], w as u32, h as u32, w*4, params);
        front = next;
        if !camera {
            gpu_tex::convert_rgba8_to_fp16_hdr(&screens[front], &lut, &mut glass);
            crate::glass::replay(&mut panels[front], &glass, w, h);
        }
        for at in [0, bytes - 4] {
            assert_eq!(screens[front][at..at+4], [139, (expected >> 8) as u8, expected as u8, 255]);
            if !camera {
                let parts = panels[front][(w-h)*w+at/4];
                assert_eq!(parts as u16, lut[139]);
                assert_eq!((parts >> 16) as u16, lut[(expected >> 8) as usize]);
                assert_eq!((parts >> 32) as u16, lut[expected as u8 as usize]);
                assert_eq!(parts >> 48, 0x3c00);
            }
        }
        last = Some(generation);
        flips += 1;
    }
    flips
}

#[test]
fn native_delivery_on_eight_rotating_workers() {
    for (video, jobs) in [(24,30), (30,30), (30,42), (60,30), (60,60)] {
        let size = if cfg!(debug_assertions) { (32,18) } else { (960,540) };
        let old = run(video, jobs, 8, false, size);
        let fixed = run(video, jobs, 8, true, size);
        std::println!("{}x{}, {} fps input, {} jobs/s, 8 workers, 10 simulated seconds: {} -> {} fresh frames",
            size.0, size.1, video, jobs, old, fixed);
        assert_eq!(fixed, 10 * core::cmp::min(video, jobs));
        assert_eq!(old, (jobs*10 + 7) / 8);
    }
    assert_eq!(run(24, 30, 1, false, (32,18)), run(24, 30, 1, true, (32,18)));
}
