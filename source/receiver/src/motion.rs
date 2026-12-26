// SPDX-License-Identifier: GPL-3.0-or-later
//! Send the current emulator image and projected glass bounds to the VISE script
//! tick. The physical surface is independent and never waits for the HUD.
use super::{
    gpu_tex::{blit_frame_rgba, AspectMode, BlitParams},
    native_prompt::Shared, vsrf::VsrfFrame, win32,
};
use core::{
    ffi::c_void,
    sync::atomic::{AtomicU32, AtomicU64, Ordering},
};
use viper::textures::ImageRect;

const HEADER: usize = 64;
const BYTES: usize = HEADER + 960 * 540 * 4;
type Window = unsafe extern "system" fn() -> usize;
type ClientRect = unsafe extern "system" fn(usize, *mut i32) -> i32;

#[derive(Default)]
pub(super) struct Motion {
    view: Option<Shared>,
    client: Option<(Window, ClientRect)>,
    retry: u64,
    sent: u64,
    params: Option<BlitParams>,
}

fn client_api() -> Option<(Window, ClientRect)> {
    unsafe {
        let fg = win32::resolve_proc("user32.dll", "GetForegroundWindow")?;
        let rect = win32::resolve_proc("user32.dll", "GetClientRect")?;
        Some((
            core::mem::transmute::<*const c_void, Window>(fg),
            core::mem::transmute::<*const c_void, ClientRect>(rect),
        ))
    }
}

fn sprite(rect: ImageRect, stage: (f32, f32)) -> Option<[f32; 4]> {
    let (w, h) = stage;
    if ![w, h, rect.x, rect.y, rect.width, rect.height]
        .iter()
        .all(|x| x.is_finite())
        || w < 320.
        || h < 240.
        || rect.x < 0.
        || rect.y < 0.
        || rect.width <= 0.
        || rect.height <= 0.
        || rect.x + rect.width > w
        || rect.y + rect.height > h
    {
        return None;
    }
    Some([
        (rect.x + rect.width * 0.5) / w,
        (rect.y + rect.height * 0.5) / h,
        rect.width / w,
        rect.height / h,
    ])
}

// The VISE host and VIper run on separate schedulers. A contended frame can
// be superseded. Never block either script thread or publish a partial image.
// SAFETY: base is an aligned, writable BYTES-byte mapping for the duration
// of the call. The two peers access metadata and pixels under the same lock.
unsafe fn publish(
    base: *mut u8,
    frame: &VsrfFrame,
    bounds: [f32; 4],
    stamp: u64,
    copy: Option<BlitParams>,
) -> bool {
    let lock = &*base.cast::<AtomicU32>();
    if lock
        .compare_exchange(0, 1, Ordering::Acquire, Ordering::Relaxed)
        .is_err()
    {
        return false;
    }
    if let Some(params) = copy {
        let pixels = core::slice::from_raw_parts_mut(base.add(HEADER), frame.bgra.len());
        // Keep the direct swizzle for the common path. If the TV has an SDR
        // adjustment, perform it during conversion, without another canvas.
        if params.brightness_pct == 100 && !params.crt_scanlines &&
           matches!(params.aspect, AspectMode::Widescreen16x9 | AspectMode::AutoFit | AspectMode::FillCrop) {
            for (dst, src) in pixels.chunks_exact_mut(4).zip(frame.bgra.chunks_exact(4)) {
                dst.copy_from_slice(&[src[2], src[1], src[0], 255]);
            }
        } else {
            let pitch = frame.width as usize * 4;
            blit_frame_rgba(&frame.bgra, frame.width, frame.height, pitch,
                            pixels, frame.width, frame.height, pitch, params);
        }
        let seq = base.add(16).cast::<u64>();
        seq.write(seq.read().wrapping_add(1).max(1));
        base.add(24).cast::<u32>().write(frame.width);
        base.add(28).cast::<u32>().write(frame.height);
    }
    base.add(32).cast::<[f32; 4]>().write(bounds);
    (&*base.add(8).cast::<AtomicU64>()).store(stamp, Ordering::Release);
    lock.store(0, Ordering::Release);
    true
}

impl Motion {
    // VISE draws in the actual viewport. The UI movie can still be 16:9
    // on an ultrawide display.
    pub(super) fn size(&mut self, fallback: (f32, f32)) -> (f32, f32) {
        if self.client.is_none() {
            self.client = client_api();
        }
        if let Some((window, client)) = self.client {
            let mut r = [0i32; 4];
            if unsafe { client(window(), r.as_mut_ptr()) } != 0 && r[2] >= 320 && r[3] >= 240 {
                return (r[2] as f32, r[3] as f32);
            }
        }
        fallback
    }

    pub(super) fn show(
        &mut self,
        now: u64,
        frame: &VsrfFrame,
        rect: ImageRect,
        stage: (f32, f32),
        params: BlitParams,
    ) -> bool {
        let Some(bounds) = sprite(rect, stage) else {
            self.hide();
            return false;
        };
        if !frame.motion
            || !frame.producer_running
            || frame.seq == 0
            || !(1..=960).contains(&frame.width)
            || !(1..=540).contains(&frame.height)
            || frame.bgra.len() != (frame.width * frame.height * 4) as usize
        {
            self.hide();
            return false;
        }
        if self.view.is_none() && now >= self.retry {
            self.view = Shared::open("Digamma.Motion.1", BYTES);
            self.retry = now.saturating_add(2000);
        }
        let Some(view) = &self.view else {
            return false;
        };
        if !unsafe {
            publish(
                view.ptr,
                frame,
                bounds,
                view.stamp(),
                (self.sent != frame.seq || self.params != Some(params)).then_some(params),
            )
        } {
            return self.sent != 0;
        }
        self.sent = frame.seq;
        self.params = Some(params);
        true
    }
    pub(super) fn hide(&mut self) {
        if let Some(view) = &self.view {
            unsafe {
                (&*view.ptr.add(8).cast::<AtomicU64>()).store(0, Ordering::Release);
            }
        }
        self.sent = 0;
    }
}
impl Drop for Motion {
    fn drop(&mut self) {
        self.hide();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn motion_buffer_is_opaque_skips_busy_and_keeps_only_latest_pixels() {
        let mut buffer = alloc::vec![0u64;BYTES/8];
        let ptr = buffer.as_mut_ptr().cast::<u8>();
        let mut f = VsrfFrame {
            width: 2,
            height: 1,
            bgra: alloc::vec![3, 2, 1, 0, 7, 6, 5, 128],
            ..Default::default()
        };
        let b = sprite(
            ImageRect {
                x: 960.,
                y: 360.,
                width: 3200.,
                height: 720.,
            },
            (5120., 1440.),
        )
        .unwrap();
        assert_eq!(b, [0.5, 0.5, 0.625, 0.5]);
        let params = BlitParams { src_bgra: true, ..Default::default() };
        assert!(unsafe { publish(ptr, &f, b, 100, Some(params)) });
        assert_eq!(&buffer[1..3], &[100, 1]);
        assert_eq!(buffer[8].to_le_bytes(), [1, 2, 3, 255, 5, 6, 7, 255]);
        f.bgra.fill(0);
        buffer[0] = 1;
        assert!(!unsafe { publish(ptr, &f, b, 120, Some(params)) });
        assert_eq!(buffer[1], 100);
        buffer[0] = 0;
        assert!(unsafe { publish(ptr, &f, b, 140, None) });
        assert_eq!(buffer[2], 1);
        assert!(unsafe { publish(ptr, &f, b, 160, Some(params)) });
        assert_eq!(buffer[2], 2);
        assert_eq!(buffer[8].to_le_bytes(), [0, 0, 0, 255, 0, 0, 0, 255]);
    }

    #[test]
    fn motion_respects_tv_brightness_scanlines_and_aspect() {
        let mut buffer = alloc::vec![0u64; BYTES/8];
        let ptr = buffer.as_mut_ptr().cast::<u8>();
        let f = VsrfFrame {
            width: 8,
            height: 4,
            bgra: alloc::vec![128; 8*4*4],
            ..Default::default()
        };
        let params = BlitParams {
            src_bgra: true, brightness_pct: 50, crt_scanlines: true,
            aspect: AspectMode::Classic4x3, ..Default::default()
        };
        assert!(unsafe { publish(ptr, &f, [0.5;4], 100, Some(params)) });
        let pixels = unsafe { core::slice::from_raw_parts(ptr.add(HEADER), f.bgra.len()) };
        assert_eq!(&pixels[..4], &[0,0,0,255]);
        assert!(pixels[4] > 0 && pixels[4] < 128);
        assert!(pixels[36] < pixels[4]);
        assert_eq!(pixels[39], 255);
    }
}
