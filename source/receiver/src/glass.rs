// SPDX-License-Identifier: GPL-3.0-or-later
//! Jason's living-room panel samples U=0..1 and V=7/16..1. The measured
//! 960x540 rail centres (270,318,366) and footer (494) agree in two views.
//! Use a square backing so all 540 rows land in the visible 9/16 at 1:1.
//! No crop, extra scaling pass or screen-space overlay in the room.

use crate::gpu_tex::TvGpuSurface;
use core::{mem::size_of_val, ptr};
use viper::native_mesh::{plausible, SgaMapContext};
use viper_rt::{layout::game as g, link::game_addr};

pub(super) struct Glass {
    images: Option<[usize; 2]>,
    layout: Option<(u32, bool)>,
    front: usize,
    unavailable: bool,
}

impl Glass {
    pub(super) const fn new() -> Self {
        Self { images: None, layout: None, front: 0, unavailable: false }
    }

    pub(super) fn release(&mut self) {
        if let Some(pair) = self.images.take() {
            for img in pair { TvGpuSurface::release_one(img); }
        }
        *self = Self::new();
    }

    pub(super) fn upload<T: Copy>(&mut self, width: u32, height: u32, frame: &[T], hdr: bool) -> Option<usize> {
        if self.unavailable || !matches!((width, height), (640,360) | (960,540) | (1280,720)) {
            return None;
        }
        let row = width as usize * if hdr { 8 } else { 4 };
        if size_of_val(frame) != row * height as usize { return None; }
        if self.images.is_none() {
            self.images = TvGpuSurface::mapped_pair(width, width, hdr);
            if self.images.is_none() {
                self.unavailable = true;
                viper::log!("Plex6: using compact Jason TV mapping (square texture unavailable)");
                return None;
            }
            self.layout = Some((width, hdr));
            viper::log!("Plex6: Jason TV {width}x{height} on {width}x{width}, first row {}, HDR={hdr}", width-height);
        }
        if self.layout != Some((width, hdr)) { return None; }
        let next = self.front ^ 1;
        let img = self.images?[next];
        // Both images are owned by this ring until the parent surface is
        // released. Only expose an image after its own validated upload.
        let ok = unsafe {
            let map: unsafe extern "C" fn(*mut SgaMapContext) -> bool =
                core::mem::transmute(game_addr(g::SGA_IMAGE_MAP.rva));
            let unmap: unsafe extern "C" fn(*mut SgaMapContext) =
                core::mem::transmute(game_addr(g::SGA_IMAGE_UNMAP.rva));
            let mut ctx = SgaMapContext::for_write(img);
            if map(&mut ctx) {
                let bytes = u64::from(ctx.row_pitch) * u64::from(width - 1) + row as u64;
                let fits = [ctx.slice_pitch, ctx.mapped_size].into_iter()
                    .all(|cap| cap == 0 || u64::from(cap) >= bytes);
                let written = fits && plausible(ctx.mapped_ptr as usize) && write_square(
                    ctx.mapped_ptr, ctx.row_pitch as usize, width as usize,
                    height as usize, row, frame,
                );
                unmap(&mut ctx);
                written
            } else { false }
        };
        if !ok {
            self.unavailable = true;
            viper::log!("Plex6: using compact Jason TV mapping (square texture map failed)");
            return None;
        }
        self.front = next;
        Some(img)
    }
}

// SAFETY: dst is the mapped square with side rows of at least row bytes
// separated by pitch, disjoint from the input RGBA8 or FP16 staging buffer.
unsafe fn write_square<T: Copy>(
    dst: *mut u8, pitch: usize, side: usize, h: usize, row: usize, frame: &[T],
) -> bool {
    if h == 0 || h >= side || row == 0 || pitch < row || dst.is_null()
        || pitch.checked_mul(side).is_none_or(|n| n > isize::MAX as usize)
        || row.checked_mul(h) != Some(size_of_val(frame))
    {
        return false;
    }
    let src = frame.as_ptr().cast::<u8>();
    let top = side - h;
    // Clear unused rows. Replicating the first row just outside the top
    // boundary prevents bilinear filtering from darkening the upper edge.
    if pitch == row {
        ptr::write_bytes(dst, 0, row * (top - 1));
        ptr::copy_nonoverlapping(src, dst.add(top * row), row * h);
    } else {
        for y in 0..top - 1 { ptr::write_bytes(dst.add(y * pitch), 0, row); }
        for y in 0..h {
            ptr::copy_nonoverlapping(src.add(y * row), dst.add((top + y) * pitch), row);
        }
    }
    ptr::copy_nonoverlapping(src, dst.add((top - 1) * pitch), row);
    true
}

// Allocation fallback only. Walk backwards so every unread row is safe.
// Align both endpoints, including the bottom row and all four corners.
pub(super) fn compact<T: Copy>(frame: &mut [T], stride: usize, height: usize) {
    if stride == 0 || height < 3 || frame.len() / stride != height { return; }
    let rows = (height * 9 + 8) / 16;
    let top = height - rows;
    for y in (0..rows).rev() {
        let sy = (y * (height - 1) + (rows-1)/2) / (rows - 1);
        frame.copy_within(sy*stride..(sy+1)*stride, (top+y)*stride);
    }
    frame.copy_within(top*stride..(top+1)*stride, (top-1)*stride);
}

#[cfg(test)]
pub(crate) fn replay(dst: &mut [u64], frame: &[u64], w: usize, h: usize) {
    assert_eq!(dst.len(), w*w);
    assert!(unsafe { write_square(dst.as_mut_ptr().cast(), w*8, w, h, w*8, frame) });
}

#[cfg(test)]
mod tests {
    use super::*;
    use alloc::vec;
    use alloc::vec::Vec;

    #[test]
    fn measured_sidebar_and_controller_icons_predict_the_same_crop_at_two_angles() {
        // Perspective-corrected positions within the visible glass. The old
        // texture took its first visible sample about 236 rows into the frame.
        for (menu_row, view_a, view_b) in [(270.,0.112,0.107),(318.,0.269,0.264),
            (366.,0.428,0.425),(399.,0.538,0.534),(494.,0.852,0.850)] {
            for y in [view_a, view_b] {
                let previous_row = (7.0 + 9.0*y) * 540.0_f32 / 16.0;
                assert!((previous_row-menu_row).abs() < 2.);
            }
        }
    }

    #[test]
    fn full_canvas_on_jasons_glass_including_padded_sdr_and_fp16_rows() {
        for (w,h) in [(640usize,360usize),(960,540),(1280,720)] {
            for bpp in [4,8] {
                let row = w*bpp;
                let src:Vec<u8> = (0..row*h).map(|i| ((i*17+i/row)%251) as u8).collect();
                for pitch in [row, row+256] {
                    let mut dst=vec![0xfdu8; pitch*w+64];
                    assert!(unsafe {write_square(dst.as_mut_ptr(),pitch,w,h,row,&src)});
                    // Independently sample the native UV span at texel centres.
                    for y in 0..h {
                        let sy = ((7*h+9*y)*2+9)*w/(32*h);
                        let at = sy*pitch;
                        assert_eq!(&dst[at..at+row],&src[y*row..(y+1)*row]);
                        assert!(dst[at+row..at+pitch].iter().all(|&b| b==0xfd));
                    }
                    assert!(dst[pitch*w..].iter().all(|&b| b==0xfd));
                    assert_eq!(&dst[(w-h-1)*pitch..(w-h-1)*pitch+row],&src[..row]);
                }
            }
        }
    }

    #[test]
    fn bad_pitch_and_truncated_frame_are_rejected_before_copy() {
        let mut out=[77u8;256];
        let ptr=out.as_mut_ptr();
        assert!(!unsafe {write_square(ptr,15,16,9,16,&[0u8;144])});
        assert!(!unsafe {write_square(ptr,16,16,9,16,&[0u8;143])});
        assert!(out.iter().all(|&v| v==77));
    }

    #[test]
    fn compact_path_keeps_edges_and_order_when_square_textures_are_unavailable() {
        for h in [360usize,540,720] {
            let mut rows:Vec<usize>=(0..h*3).collect();
            compact(&mut rows,3,h);
            let top=h-(h*9+8)/16;
            assert_eq!(&rows[top*3..top*3+3], &[0,1,2]);
            assert_eq!(&rows[(h-1)*3..], &[h*3-3,h*3-2,h*3-1]);
            assert!(rows[top*3..].windows(2).all(|p|p[0]<p[1]));
        }
    }
}
