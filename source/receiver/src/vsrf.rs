//! Independent VIper Surface Protocol v1 (`VSRF`) consumer for `<game>\tv_surface.shm`.
//!
//! Uses a dedicated region file (`tv_surface.shm`) — completely separate from `phone_surface.shm`
//! and `surfaces/active_phone.toml` — so any external video player, FFmpeg/mpv bridge, or
//! `viper-cef-host` instance can stream web pages (YouTube, Twitch, Plex, Jellyfin) or local
//! videos onto the in-world TV without ever colliding with `viper-phone-os`.

use alloc::vec::Vec;
use core::sync::atomic::{AtomicU32, AtomicU64, Ordering};

/// `"VSRF"` in little-endian (`surface/PROTOCOL.md`).
pub const VSRF_MAGIC: u32 = 0x4652_5356;
pub const VSRF_VERSION: u32 = 1;
pub const HEADER_SIZE: usize = 4096;

// Byte offsets from `surface/PROTOCOL.md`.
const OFF_MAGIC: usize = 0;
const OFF_VERSION: usize = 4;
const OFF_REGION_SIZE: usize = 8;
const OFF_MAX_WIDTH: usize = 16;
const OFF_MAX_HEIGHT: usize = 20;
const OFF_BUFFERS_OFFSET: usize = 24;
const OFF_SLOTS: usize = 32;
const SLOT_STRIDE: usize = 32;
const OFF_MIDDLE: usize = 128;
const OFF_CONSUMER_FRONT: usize = 136;
const OFF_PRODUCER_STATE: usize = 140;
const OFF_CONSUMER_HB: usize = 160;
const OFF_REQ_WIDTH: usize = 168;
const OFF_REQ_HEIGHT: usize = 172;
const OFF_VISIBLE: usize = 176;
const OFF_FOCUSED: usize = 180;
const OFF_PUBLISH_SEQ: usize = 184;
// Private marker in the producer's unused VSRF v1 header extension. Only
// Plex6 guarantees a sequence number for every published slot.
const OFF_PLEX6: usize = 192;
const PLEX6_TAG:u32 = u32::from_le_bytes(*b"PLX6");
const DIGAMMA_TAG:u32 = u32::from_le_bytes(*b"DGTV");
const OFF_PRODUCER_HB: usize = 152;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub(crate) enum App { #[default] Plex, Digamma }

impl App {
    pub(crate) const fn surface(self) -> &'static str {
        match self {
            Self::Plex => "tv_surface.shm",
            Self::Digamma => "digamma_tv.shm",
        }
    }
    pub(crate) const fn origin(self) -> Origin {
        match self { Self::Plex => Origin::Plex6, Self::Digamma => Origin::Digamma }
    }
    fn matches(self, tag:u32) -> bool {
        self.origin() == identify(tag,1)
    }
}

fn known_tag(tag:u32) -> bool { matches!(tag, PLEX6_TAG | DIGAMMA_TAG) }

// Producer timestamps and VIper time have independent origins. Only compare
// how long the producer counter has been stationary on the consumer clock.
#[derive(Default)]
struct Watchdog { seen: Option<(u64,u64)> }
impl Watchdog {
    fn live(&mut self, heartbeat:u64, now:u64) -> bool {
        if let Some((old,since))=self.seen {
            if old==heartbeat { return now.saturating_sub(since) < 4000; }
        }
        self.seen=Some((heartbeat,now));
        true
    }
}
// Private PLX6 extension. Only the receiver writes the PID and rectangle.
// The Windows companion owns the video counters and playback state.
const OFF_RECEIVER_PID: usize = 196;
const OFF_ALIGNED_RECT: usize = 200;
const OFF_PRESENTED: usize = 208;
const OFF_PRODUCED: usize = 212;
const OFF_VIDEO_MODE: usize = 216;
// Digamma-only reserved words, one per owned slot, published before MIDDLE.
const OFF_MOTION_SLOTS: usize = 224;
// The player writes 1 on request. The receiver consumes it once or clears
// it when the session loses the remote. No other VSRF producer owns this bit.
const OFF_SETTINGS_REQUEST: usize = 220;
const TV_PROTOCOL: u32 = 0x31565450;
const TV_CAPS: usize = 240;
const TV_ACTUAL: usize = 244;
const TV_REQUEST: usize = 300;
pub(crate) const TV_COUNT: usize = 13;
pub(crate) type TvWords = [u32; TV_COUNT];

// Safety: the aligned header belongs to an attached PLX6 or DGTV producer.
// This control channel is independent of quit at 220 and motion at 224..236.
unsafe fn revoke_tv(base: *mut u8) {
    let field = |offset| &*base.add(offset).cast::<AtomicU32>();
    field(TV_CAPS).store(0, Ordering::Release);
    for i in 0..TV_COUNT {
        field(TV_REQUEST + 4*i).store(0, Ordering::Release);
    }
}

// The producer requests absolute values plus one so zero always means idle.
// Publish accepted values before acknowledging the corresponding requests.
// The callback only validates and updates configuration in memory.
unsafe fn exchange_tv(base: *mut u8, app: App, actual: TvWords, accept: bool,
                     apply: impl FnOnce(TvWords) -> TvWords) {
    let field = |offset| &*base.add(offset).cast::<AtomicU32>();
    if !app.matches(field(OFF_PLEX6).load(Ordering::Acquire)) { return; }
    let live = || [OFF_PRODUCER_STATE, OFF_VISIBLE, OFF_FOCUSED].iter()
        .all(|&offset| field(offset).load(Ordering::Acquire) == 1);
    if !accept || !live() { revoke_tv(base); return; }
    let caps = field(TV_CAPS);
    let negotiated = caps.load(Ordering::Acquire) == TV_PROTOCOL;
    let changes: TvWords = core::array::from_fn(|i| field(TV_REQUEST + 4*i).load(Ordering::Acquire));
    if !live() { revoke_tv(base); return; }
    let values = if negotiated && changes.iter().any(|&word| word != 0) {
        apply(changes)
    } else { actual };
    for (i, value) in values.into_iter().enumerate() {
        let current = field(TV_ACTUAL + 4*i);
        if current.load(Ordering::Relaxed) != value { current.store(value, Ordering::Release); }
        if changes[i] != 0 {
            // Preserve a newer D-pad repeat queued during this tick.
            let _ = field(TV_REQUEST + 4*i).compare_exchange(
                changes[i], 0, Ordering::AcqRel, Ordering::Acquire);
        }
    }
    if !live() { revoke_tv(base); }
    else if !negotiated { caps.store(TV_PROTOCOL, Ordering::Release); }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub(crate) struct PlexStats {
    pub presented: u32,
    pub produced: u32,
    pub mode: u32,
}

// SAFETY: callers keep the aligned VSRF header mapped through the entire operation.
unsafe fn set_plex_rect(base: *mut u8, pid: u32, packed: u64) {
    let field = |offset| &*base.add(offset).cast::<AtomicU32>();
    if field(OFF_PLEX6).load(Ordering::Acquire) != PLEX6_TAG {
        return;
    }
    let rect = &*base.add(OFF_ALIGNED_RECT).cast::<AtomicU64>();
    let owner = field(OFF_RECEIVER_PID);
    if packed == 0 || pid == 0 || field(OFF_PRODUCER_STATE).load(Ordering::Acquire) != 1 {
        rect.store(0, Ordering::Release);
        owner.store(0, Ordering::Release);
    } else {
        owner.store(pid, Ordering::Relaxed);
        rect.store(packed, Ordering::Release);
    }
}

// Withdrawing the remote is not a disconnect. Leave the TV visible so the
// player keeps the decoder and audio running while we return game controls.
unsafe fn release_input(base:*mut u8, disconnect:bool) {
    let field=|offset| &*base.add(offset).cast::<AtomicU32>();
    if !known_tag(field(OFF_PLEX6).load(Ordering::Acquire)) {return;}
    field(OFF_FOCUSED).store(0,Ordering::Release);
    if disconnect {field(OFF_VISIBLE).store(0,Ordering::Release);}
    field(OFF_SETTINGS_REQUEST).store(0, Ordering::Release);
    revoke_tv(base);
}

// SAFETY: same aligned, live mapping as set_plex_rect. Discard stale requests
// even when a focus handoff or producer shutdown races this call.
unsafe fn take_plex_settings(base: *mut u8) -> bool {
    take_command(base, PLEX6_TAG, 1)
}

unsafe fn take_command(base:*mut u8, tag:u32, command:u32) -> bool {
    let field = |offset| &*base.add(offset).cast::<AtomicU32>();
    if field(OFF_PLEX6).load(Ordering::Acquire) != tag {
        return false;
    }
    let request = field(OFF_SETTINGS_REQUEST);
    request.load(Ordering::Acquire) == command
        && request.compare_exchange(command, 0, Ordering::AcqRel, Ordering::Acquire).is_ok()
        && field(OFF_PRODUCER_STATE).load(Ordering::Acquire) == 1
        && field(OFF_VISIBLE).load(Ordering::Acquire) == 1
        && field(OFF_FOCUSED).load(Ordering::Acquire) == 1
}

// SAFETY: same aligned, live mapping as set_plex_rect.
unsafe fn read_plex_stats(base: *mut u8) -> Option<PlexStats> {
    let get = |offset| (&*base.add(offset).cast::<AtomicU32>()).load(Ordering::Acquire);
    let tag=get(OFF_PLEX6);
    if !known_tag(tag) || get(OFF_PRODUCER_STATE)!=1 {
        return None;
    }
    Some(PlexStats {
        mode: if tag==DIGAMMA_TAG { 0 } else { get(OFF_VIDEO_MODE) },
        presented: get(OFF_PRESENTED),
        produced: get(OFF_PRODUCED),
    })
}

#[derive(Debug, PartialEq, Eq, Clone, Copy)]
pub(crate) enum Origin { Absent, Other, Stopped, Plex6, Digamma }

fn identify(tag:u32, running:u32) -> Origin {
    if !known_tag(tag) {Origin::Other}
    else if running!=1 {Origin::Stopped}
    else if tag==DIGAMMA_TAG {Origin::Digamma}
    else {Origin::Plex6}
}

/// Parsed immutable fields from a `VSRF` v1 header.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct VsrfHeader {
    pub version: u32,
    pub region_size: u64,
    pub max_width: u32,
    pub max_height: u32,
    pub buffers_offset: u64,
    pub slot_bytes: usize,
}

/// Validates and parses a `VSRF` v1 header from raw bytes.
pub fn parse_vsrf_header(bytes: &[u8]) -> Option<VsrfHeader> {
    if bytes.len() < HEADER_SIZE {
        return None;
    }
    let magic = u32::from_le_bytes(bytes[OFF_MAGIC..OFF_MAGIC + 4].try_into().ok()?);
    let version = u32::from_le_bytes(bytes[OFF_VERSION..OFF_VERSION + 4].try_into().ok()?);
    if magic != VSRF_MAGIC || version != VSRF_VERSION {
        return None;
    }
    let region_size = u64::from_le_bytes(bytes[OFF_REGION_SIZE..OFF_REGION_SIZE + 8].try_into().ok()?);
    let max_width = u32::from_le_bytes(bytes[OFF_MAX_WIDTH..OFF_MAX_WIDTH + 4].try_into().ok()?);
    let max_height = u32::from_le_bytes(bytes[OFF_MAX_HEIGHT..OFF_MAX_HEIGHT + 4].try_into().ok()?);
    let buffers_offset =
        u64::from_le_bytes(bytes[OFF_BUFFERS_OFFSET..OFF_BUFFERS_OFFSET + 8].try_into().ok()?);
    if max_width == 0 || max_height == 0 || max_width > 4096 || max_height > 4096 {
        return None;
    }
    let raw_slot = (max_width as usize)
        .checked_mul(max_height as usize)?
        .checked_mul(4)?;
    let slot_bytes = (raw_slot + 4095) & !4095;
    let min_end = (buffers_offset as usize).checked_add(slot_bytes.checked_mul(3)?)?;
    if (region_size as usize) < min_end {
        return None;
    }
    Some(VsrfHeader {
        version,
        region_size,
        max_width,
        max_height,
        buffers_offset,
        slot_bytes,
    })
}

/// Frame snapshot read from a `VSRF` region (BGRA8 top-down).
#[derive(Clone, Debug, Default)]
pub struct VsrfFrame {
    pub motion: bool,
    pub width: u32,
    pub height: u32,
    pub seq: u64,
    pub producer_running: bool,
    pub bgra: Vec<u8>,
}

/// Pure lock-free triple-buffer consumer poll operating on a mapped `VSRF` byte region.
///
/// # Safety
/// `base` must point to a valid mapped `VSRF` v1 region of at least `hdr.region_size` bytes.
pub unsafe fn poll_vsrf_region(
    base: *mut u8,
    hdr: &VsrfHeader,
    now_ms: u64,
    req_w: u32,
    req_h: u32,
    visible: bool,
    focused: bool,
    last_seq: u64,
    out: &mut VsrfFrame,
) -> bool {
    let hb = &*(base.add(OFF_CONSUMER_HB) as *const AtomicU64);
    hb.store(now_ms, Ordering::Relaxed);
    let rw = &*(base.add(OFF_REQ_WIDTH) as *const AtomicU32);
    let rh = &*(base.add(OFF_REQ_HEIGHT) as *const AtomicU32);
    rw.store(req_w, Ordering::Relaxed);
    rh.store(req_h, Ordering::Relaxed);
    let vis = &*(base.add(OFF_VISIBLE) as *const AtomicU32);
    let foc = &*(base.add(OFF_FOCUSED) as *const AtomicU32);
    vis.store(u32::from(visible), Ordering::Relaxed);
    foc.store(u32::from(focused), Ordering::Relaxed);

    let pstate = (&*(base.add(OFF_PRODUCER_STATE) as *const AtomicU32)).load(Ordering::Acquire);
    out.producer_running = pstate == 1;

    let middle = &*(base.add(OFF_MIDDLE) as *const AtomicU32);
    let front_cell = &*(base.add(OFF_CONSUMER_FRONT) as *const AtomicU32);
    let mut front = front_cell.load(Ordering::Relaxed) & 3;
    if front >= 3 {
        front = 0;
    }

    let mid = middle.load(Ordering::Acquire);
    if (mid & 4) != 0 {
        let prev = middle.swap(front, Ordering::AcqRel);
        let next_front = prev & 3;
        if next_front < 3 {
            front = next_front;
            front_cell.store(front, Ordering::Relaxed);
        }
    }

    let slot_off = OFF_SLOTS + (front as usize) * SLOT_STRIDE;
    let sw = (&*(base.add(slot_off) as *const AtomicU32)).load(Ordering::Acquire);
    let sh = (&*(base.add(slot_off + 4) as *const AtomicU32)).load(Ordering::Acquire);
    let slot_seq = (&*(base.add(slot_off + 24) as *const AtomicU64)).load(Ordering::Acquire);
    let tag = (&*base.add(OFF_PLEX6).cast::<AtomicU32>()).load(Ordering::Acquire);
    let effective_seq = if known_tag(tag) {
        if !visible || !focused || !out.producer_running {
            (&*base.add(OFF_SETTINGS_REQUEST).cast::<AtomicU32>()).store(0, Ordering::Release);
            revoke_tv(base);
        }
        // Plex6 writes the pixels and slot sequence before exchanging MIDDLE.
        // Our acquired front stays ours until the next swap. The global counter
        // can already describe a later slot, which must not be deduplicated.
        slot_seq
    } else {
        let pub_seq = (&*base.add(OFF_PUBLISH_SEQ).cast::<AtomicU64>()).load(Ordering::Acquire);
        slot_seq.max(pub_seq)
    };

    if effective_seq == 0 || effective_seq == last_seq {
        return false;
    }
    let w = sw.clamp(1, hdr.max_width);
    let h = sh.clamp(1, hdr.max_height);
    let buf_off = (hdr.buffers_offset as usize) + (front as usize) * hdr.slot_bytes;
    let src_stride = (hdr.max_width as usize) * 4;
    let row_bytes = (w as usize) * 4;
    let need = row_bytes * (h as usize);
    if out.bgra.len() != need {
        out.bgra.resize(need, 0);
    }
    let src_base = base.add(buf_off);
    if row_bytes == src_stride {
        core::ptr::copy_nonoverlapping(src_base, out.bgra.as_mut_ptr(), need);
    } else {
        for y in 0..h as usize {
            core::ptr::copy_nonoverlapping(
                src_base.add(y * src_stride),
                out.bgra.as_mut_ptr().add(y * row_bytes),
                row_bytes,
            );
        }
    }
    out.width = w;
    out.height = h;
    out.seq = effective_seq;
    out.motion = tag == DIGAMMA_TAG &&
        (&*base.add(OFF_MOTION_SLOTS + front as usize * 4).cast::<AtomicU32>()).load(Ordering::Acquire) == 1;
    true
}

#[cfg(all(target_os = "windows", target_arch = "x86_64"))]
mod win_impl {
    use super::*;
    use alloc::format;
    use alloc::string::String;
    use core::ffi::c_void;
    use viper_rt::sys::{self, WidePath};
    use viper_rt::win32;

    type Handle = *mut c_void;
    const INVALID_HANDLE: isize = -1;
    const GENERIC_READ: u32 = 0x8000_0000;
    const GENERIC_WRITE: u32 = 0x4000_0000;
    const FILE_SHARE_RW: u32 = 0x0000_0007;
    const OPEN_EXISTING: u32 = 3;
    const PAGE_READWRITE: u32 = 0x04;
    const FILE_MAP_ALL_ACCESS: u32 = 0x000F_001F;

    struct ShmApis {
        create_file_w: unsafe extern "system" fn(
            *const u16,
            u32,
            u32,
            *mut c_void,
            u32,
            u32,
            Handle,
        ) -> Handle,
        create_file_mapping_w:
            unsafe extern "system" fn(Handle, *mut c_void, u32, u32, u32, *const u16) -> Handle,
        map_view_of_file: unsafe extern "system" fn(Handle, u32, u32, u32, usize) -> *mut c_void,
        unmap_view_of_file: unsafe extern "system" fn(*const c_void) -> i32,
        close_handle: unsafe extern "system" fn(Handle) -> i32,
        file_size: unsafe extern "system" fn(Handle, *mut i64) -> i32,
    }

    unsafe fn resolve_fn<T: Copy>(base: *const u8, name: &str) -> Option<T> {
        let p = win32::find_export(base, name)?;
        Some(core::mem::transmute_copy::<*const c_void, T>(&p))
    }

    fn resolve_apis() -> Option<ShmApis> {
        unsafe {
            let k32 = win32::find_module("kernel32.dll")?;
            Some(ShmApis {
                create_file_w: resolve_fn(k32, "CreateFileW")?,
                create_file_mapping_w: resolve_fn(k32, "CreateFileMappingW")?,
                map_view_of_file: resolve_fn(k32, "MapViewOfFile")?,
                unmap_view_of_file: resolve_fn(k32, "UnmapViewOfFile")?,
                close_handle: resolve_fn(k32, "CloseHandle")?,
                file_size: resolve_fn(k32, "GetFileSizeEx")?,
            })
        }
    }

    pub struct VsrfConsumer {
        apis: Option<ShmApis>,
        file: Handle,
        mapping: Handle,
        view: *mut u8,
        header: Option<VsrfHeader>,
        last_probe_ms: u64,
        pub(crate) app: App,
        watchdog: Watchdog,
        attached: bool,
    }

    impl VsrfConsumer {
        pub fn new() -> Self {
            Self {
                apis: None,
                file: core::ptr::null_mut(),
                mapping: core::ptr::null_mut(),
                view: core::ptr::null_mut(),
                header: None,
                last_probe_ms: 0,
                app: App::Plex,
                watchdog: Watchdog::default(),
                attached: false,
            }
        }

        pub fn is_connected(&self) -> bool {
            !self.view.is_null() && self.header.is_some()
        }

        pub(crate) fn digamma_closed(&mut self, now: u64) -> bool {
            if self.app != App::Digamma || !self.is_connected() { return false; }
            unsafe {
                let hb = (&*self.view.add(OFF_PRODUCER_HB).cast::<AtomicU64>()).load(Ordering::Acquire);
                !self.watchdog.live(hb, now)
                    || take_command(self.view, DIGAMMA_TAG, 2)
                    || self.plex_stats().is_none()
            }
        }

        // Inspect the header first. An unrelated source never receives a
        // heartbeat, a focus bit, or a buffer swap on behalf of Watch Plex.
        pub(crate) fn origin(&mut self, now_ms:u64, first:bool) -> Origin {
            if first { self.last_probe_ms=0; }
            if !self.is_connected() && !self.try_connect(now_ms,true) {return Origin::Absent;}
            unsafe {
                let get=|offset| (&*self.view.add(offset).cast::<AtomicU32>()).load(Ordering::Acquire);
                let tag = get(OFF_PLEX6);
                if !self.app.matches(tag) { return Origin::Other; }
                identify(tag,get(OFF_PRODUCER_STATE))
            }
        }

        pub(crate) fn release_plex_input(&self, disconnect:bool) {
            if self.attached && self.is_connected() {unsafe {release_input(self.view,disconnect)}}
        }

        pub(crate) fn take_settings_request(&self) -> bool {
            self.is_connected() && unsafe { take_plex_settings(self.view) }
        }

        pub(crate) fn exchange_settings(&self, values: TvWords, accept: bool,
                                        apply: impl FnOnce(TvWords) -> TvWords) {
            if !self.attached || !self.is_connected() { return; }
            unsafe { exchange_tv(self.view, self.app, values, accept, apply) }
        }

        pub(crate) fn publish_plex_rect(&self, packed: u64) {
            if self.is_connected() {
                let pid = if packed == 0 { 0 } else { win32::current_process_id() };
                unsafe { set_plex_rect(self.view, pid, packed) }
            }
        }

        pub(crate) fn plex_stats(&self) -> Option<PlexStats> {
            if !self.is_connected() { return None; }
            unsafe { read_plex_stats(self.view) }
        }

        pub fn disconnect(&mut self) {
            self.release_plex_input(true);
            if self.attached { self.publish_plex_rect(0); }
            self.attached = false;
            self.watchdog = Watchdog::default();
            if let Some(apis) = self.apis.as_ref() {
                unsafe {
                    if !self.view.is_null() {
                        (apis.unmap_view_of_file)(self.view as *const c_void);
                    }
                    if !self.mapping.is_null() {
                        (apis.close_handle)(self.mapping);
                    }
                    if !self.file.is_null() {
                        (apis.close_handle)(self.file);
                    }
                }
            }
            self.view = core::ptr::null_mut();
            self.mapping = core::ptr::null_mut();
            self.file = core::ptr::null_mut();
            self.header = None;
        }

        fn try_connect(&mut self, now_ms: u64, plex: bool) -> bool {
            if now_ms.saturating_sub(self.last_probe_ms) < 1000 {
                return false;
            }
            self.last_probe_ms = now_ms;
            if self.apis.is_none() {
                self.apis = resolve_apis();
            }
            let Some(apis) = self.apis.as_ref() else {
                return false;
            };
            // Only Watch Plex uses the Windows host path. Generic VSRF keeps
            // its original game folder for other producers.
            let base = if plex || self.app==App::Digamma {
                let Some(host)=crate::companion::runner_dir() else {return false;};
                host
            } else {
                String::from_utf16_lossy(&sys::exe_dir())
            };
            let trimmed = base.trim_end_matches(|c| c == '\\' || c == '/' || c == '\0');
            if trimmed.is_empty() {return false;}
            let path = WidePath::join(&[], &format!("{trimmed}\\{}", self.app.surface()));
            unsafe {
                let file = (apis.create_file_w)(
                    path.units().as_ptr(),
                    GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_RW,
                    core::ptr::null_mut(),
                    OPEN_EXISTING,
                    0,
                    core::ptr::null_mut(),
                );
                if file.is_null() || file as isize == INVALID_HANDLE {
                    return false;
                }
                // Check the opened handle itself. Guest file APIs may refer
                // to a different filesystem than the Windows host.
                let mut size=0i64;
                if (apis.file_size)(file,&mut size)==0 || size<HEADER_SIZE as i64 {
                    (apis.close_handle)(file);
                    return false;
                }
                let file_size=size as u64;
                let mapping = (apis.create_file_mapping_w)(
                    file,
                    core::ptr::null_mut(),
                    PAGE_READWRITE,
                    0,
                    0,
                    core::ptr::null(),
                );
                if mapping.is_null() {
                    (apis.close_handle)(file);
                    return false;
                }
                let view = (apis.map_view_of_file)(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0) as *mut u8;
                if view.is_null() {
                    (apis.close_handle)(mapping);
                    (apis.close_handle)(file);
                    return false;
                }
                let hdr_slice = core::slice::from_raw_parts(view, HEADER_SIZE);
                let Some(hdr) = parse_vsrf_header(hdr_slice) else {
                    (apis.unmap_view_of_file)(view as *const c_void);
                    (apis.close_handle)(mapping);
                    (apis.close_handle)(file);
                    return false;
                };
                if file_size < hdr.region_size {
                    (apis.unmap_view_of_file)(view as *const c_void);
                    (apis.close_handle)(mapping);
                    (apis.close_handle)(file);
                    return false;
                }
                self.file = file;
                self.mapping = mapping;
                self.view = view;
                self.header = Some(hdr);
                true
            }
        }

        pub fn poll(
            &mut self,
            now_ms: u64,
            req_w: u32,
            req_h: u32,
            visible: bool,
            focused: bool,
            last_seq: u64,
            out: &mut VsrfFrame,
        ) -> bool {
            if !self.is_connected() && !self.try_connect(now_ms,false) {
                return false;
            }
            let Some(hdr) = self.header else {
                return false;
            };
            unsafe {
                if self.app==App::Digamma {
                    let tag=(&*self.view.add(OFF_PLEX6).cast::<AtomicU32>()).load(Ordering::Acquire);
                    if !self.app.matches(tag) { out.producer_running=false; return false; }
                }
                self.attached = true;
                poll_vsrf_region(
                    self.view,
                    &hdr,
                    now_ms,
                    req_w,
                    req_h,
                    visible,
                    focused,
                    last_seq,
                    out,
                )
            }
        }
    }

    impl Drop for VsrfConsumer {
        fn drop(&mut self) {
            self.disconnect();
        }
    }
}

#[cfg(not(all(target_os = "windows", target_arch = "x86_64")))]
mod win_impl {
    use super::*;

    pub struct VsrfConsumer { pub(crate) app: App }

    impl VsrfConsumer {
        pub fn new() -> Self {
            Self { app: App::Plex }
        }
        pub(crate) fn digamma_closed(&mut self, _now:u64) -> bool { false }
        pub fn is_connected(&self) -> bool {
            false
        }
        pub(crate) fn origin(&mut self, _now_ms:u64, _first:bool) -> Origin {Origin::Absent}
        pub(crate) fn release_plex_input(&self, _disconnect:bool) {}
        pub(crate) fn take_settings_request(&self) -> bool { false }
        pub(crate) fn exchange_settings(&self, _: TvWords, _: bool, _: impl FnOnce(TvWords) -> TvWords) {}
        pub(crate) fn publish_plex_rect(&self, _packed: u64) {}
        pub(crate) fn plex_stats(&self) -> Option<PlexStats> { None }
        pub fn disconnect(&mut self) {}
        pub fn poll(
            &mut self,
            _now_ms: u64,
            _req_w: u32,
            _req_h: u32,
            _visible: bool,
            _focused: bool,
            _last_seq: u64,
            _out: &mut VsrfFrame,
        ) -> bool {
            false
        }
    }
}

pub use win_impl::VsrfConsumer;

#[cfg(test)]
#[path = "replay.rs"]
mod replay;

#[cfg(test)]
mod plex_origin_tests {
    use super::*;
    #[test]
    fn classify_only_the_plex6_extension() {
        assert_eq!(identify(0,1),Origin::Other);
        assert_eq!(identify(0x12345678,1),Origin::Other);
        assert_eq!(identify(0x36584c50,0),Origin::Stopped);
        assert_eq!(identify(0x36584c50,1),Origin::Plex6);
    }

    // Naturally aligned header atomics, followed by three page-sized slots.
    #[repr(align(8))]
    struct Region([u8; HEADER_SIZE * 4]);

    impl Region {
        fn new(tag: u32) -> Self {
            let mut r = Self([0; HEADER_SIZE * 4]);
            r.0[OFF_PLEX6..OFF_PLEX6 + 4].copy_from_slice(&tag.to_le_bytes());
            r.0[OFF_PRODUCER_STATE] = 1;
            r.0[OFF_MIDDLE] = 1;
            r
        }

        fn slot(&mut self, index: usize, width: u8, seq: u64, pixels: &[u8; 16]) {
            let meta = OFF_SLOTS + index * SLOT_STRIDE;
            self.0[meta] = width;
            self.0[meta + 4] = 2;
            self.0[meta + 24..meta + 32].copy_from_slice(&seq.to_le_bytes());
            let begin = (index + 1) * HEADER_SIZE;
            self.0[begin..begin + 16].copy_from_slice(pixels);
        }

        fn poll(&mut self, out: &mut VsrfFrame) -> bool {
            self.poll_with_focus(out, true, true)
        }

        fn poll_with_focus(&mut self, out: &mut VsrfFrame, visible: bool, focused: bool) -> bool {
            let hdr = VsrfHeader {
                version: VSRF_VERSION,
                region_size: self.0.len() as u64,
                max_width: 2,
                max_height: 2,
                buffers_offset: HEADER_SIZE as u64,
                slot_bytes: HEADER_SIZE,
            };
            unsafe { poll_vsrf_region(self.0.as_mut_ptr(), &hdr, 321, 2, 2, visible, focused, out.seq, out) }
        }
    }

    #[test]
    fn native_sources_have_independent_files_and_identities() {
        assert_ne!(App::Plex.surface(),App::Digamma.surface());
        assert_eq!(identify(0x56544744,1),Origin::Digamma);
        assert_eq!(identify(0x56544744,0),Origin::Stopped);
        for app in [App::Plex,App::Digamma] {
            assert_eq!(app.matches(PLEX6_TAG),app==App::Plex);
            assert_eq!(app.matches(DIGAMMA_TAG),app==App::Digamma);
            assert!(!app.matches(0));
        }
    }

    #[test]
    fn digamma_sparse_menu_frames_deliver_every_odd_and_even_selection() {
        let mut r = Region::new(DIGAMMA_TAG);
        let mut frame = VsrfFrame::default();
        let mut back = 2;
        for seq in 1..=12 {
            let pixels = [seq as u8; 16];
            r.slot(back, 2, seq, &pixels);
            r.0[OFF_MOTION_SLOTS + back * 4] = (seq & 1) as u8;
            let previous = r.0[OFF_MIDDLE];
            r.0[OFF_MIDDLE] = back as u8 | 4;
            r.0[OFF_PUBLISH_SEQ] = seq as u8;
            back = (previous & 3) as usize;
            assert!(r.poll(&mut frame));
            assert_eq!(frame.seq, seq);
            assert_eq!(frame.motion, seq & 1 != 0);
            assert_eq!(frame.bgra, pixels);
            assert!(!r.poll(&mut frame));
        }
    }

    #[test]
    fn motion_flag_only_follows_digamma_gameplay() {
        for (tag, value, expected) in [(PLEX6_TAG,1,false),(DIGAMMA_TAG,2,false),(DIGAMMA_TAG,1,true)] {
            let mut r = Region::new(tag);
            r.slot(2, 2, 1, &[0; 16]);
            r.0[OFF_MIDDLE] = 6;
            r.0[OFF_MOTION_SLOTS + 8] = value;
            let mut frame = VsrfFrame::default();
            assert!(r.poll(&mut frame));
            assert_eq!(frame.motion, expected);
        }
    }

    #[test]
    fn digamma_uses_its_own_slot_and_quit_channel_only() {
        let mut r=Region::new(DIGAMMA_TAG);
        r.slot(0,2,7,&[48;16]);
        r.0[OFF_PUBLISH_SEQ]=12;
        r.0[OFF_VIDEO_MODE]=1;
        let mut frame=VsrfFrame::default();
        assert!(r.poll(&mut frame));
        assert_eq!(frame.seq,7); // Ignore the newer frame in a different slot.
        assert_eq!(frame.bgra,&[48;16]);
        let base=r.0.as_mut_ptr();
        assert_eq!(unsafe {read_plex_stats(base)}.unwrap().mode,0);
        r.0[OFF_SETTINGS_REQUEST]=1;
        assert!(!unsafe {take_plex_settings(base)});
        assert!(!unsafe {take_command(base,DIGAMMA_TAG,2)});
        r.0[OFF_SETTINGS_REQUEST]=2;
        assert!(unsafe {take_command(base,DIGAMMA_TAG,2)});
        assert!(!unsafe {take_command(base,DIGAMMA_TAG,2)});
        r.0[OFF_SETTINGS_REQUEST]=2;
        unsafe {release_input(base,false);}
        assert_eq!(r.0[OFF_FOCUSED],0);
        assert_eq!(r.0[OFF_VISIBLE],1);
        assert!(!unsafe {take_command(base,DIGAMMA_TAG,2)});
        unsafe {release_input(base,true);}
        assert_eq!(r.0[OFF_VISIBLE],0);
        let mut plex=Region::new(PLEX6_TAG);
        plex.0[OFF_SETTINGS_REQUEST]=2;
        assert!(!unsafe {take_command(plex.0.as_mut_ptr(),DIGAMMA_TAG,2)});
        assert_eq!(plex.0[OFF_SETTINGS_REQUEST],2);
    }

    #[test]
    fn heartbeat_watchdog_tolerates_paused_frames_and_detects_dead_producer() {
        let mut w=Watchdog::default();
        assert!(w.live(900_000,3));
        assert!(w.live(900_000,4002));
        assert!(w.live(900_001,4003));
        assert!(!w.live(900_001,8003));
    }

    #[test]
    fn tv_settings_require_negotiation_and_revoke_without_replay() {
        let values = [5; TV_COUNT];
        for (app, tag) in [(App::Plex, PLEX6_TAG), (App::Digamma, DIGAMMA_TAG)] {
            let mut r = Region::new(tag);
            let mut frame = VsrfFrame::default();
            r.poll(&mut frame);
            let base = r.0.as_mut_ptr();
            let field = |offset| unsafe { &*base.add(offset).cast::<AtomicU32>() };
            let idle = |accept| unsafe {
                exchange_tv(base, app, values, accept, |_| panic!("unexpected TV request"))
            };
            field(TV_REQUEST).store(3,Ordering::Release);
            idle(true);
            assert_eq!(field(TV_CAPS).load(Ordering::Acquire),TV_PROTOCOL);
            assert_eq!(field(TV_ACTUAL+48).load(Ordering::Acquire),5);
            assert_eq!(field(TV_REQUEST).load(Ordering::Acquire),0);
            field(OFF_SETTINGS_REQUEST).store(2,Ordering::Release);
            field(OFF_MOTION_SLOTS+8).store(1,Ordering::Release);
            for i in 0..TV_COUNT { field(TV_REQUEST+4*i).store(2,Ordering::Release); }
            unsafe {
                exchange_tv(base, app, values, true, |changes| {
                    assert_eq!(changes, [2; TV_COUNT]);
                    field(TV_REQUEST).store(3,Ordering::Release);
                    [1; TV_COUNT]
                });
            }
            assert_eq!(field(OFF_SETTINGS_REQUEST).load(Ordering::Acquire),2);
            assert_eq!(field(OFF_MOTION_SLOTS+8).load(Ordering::Acquire),1);
            assert_eq!(field(TV_REQUEST).load(Ordering::Acquire),3);
            for i in 0..TV_COUNT {
                assert_eq!(field(TV_ACTUAL+4*i).load(Ordering::Acquire),1);
                if i!=0 { assert_eq!(field(TV_REQUEST+4*i).load(Ordering::Acquire),0); }
            }
            // A menu or camera handoff must not apply an already queued repeat.
            idle(false);
            assert_eq!(field(TV_CAPS).load(Ordering::Acquire),0);
            assert_eq!(field(TV_REQUEST).load(Ordering::Acquire),0);
            idle(true);
            for gate in [OFF_FOCUSED, OFF_VISIBLE, OFF_PRODUCER_STATE] {
                field(TV_REQUEST).store(5,Ordering::Release);
                field(gate).store(0,Ordering::Release);
                idle(true);
                assert_eq!(field(TV_CAPS).load(Ordering::Acquire),0);
                field(gate).store(1,Ordering::Release);
                idle(true);
            }
            field(TV_REQUEST).store(5,Ordering::Release);
            unsafe {release_input(base,false);}
            assert_eq!(field(TV_CAPS).load(Ordering::Acquire),0);
            assert_eq!(field(TV_REQUEST).load(Ordering::Acquire),0);
            for wrong in [0,PLEX6_TAG,DIGAMMA_TAG] {
                if wrong == tag { continue; }
                let mut foreign=Region::new(wrong);
                foreign.0[TV_REQUEST]=2;
                let before=foreign.0;
                unsafe {exchange_tv(foreign.0.as_mut_ptr(),app,values,true, |_| unreachable!())}
                assert_eq!(before,foreign.0);
            }
        }
    }

    #[test]
    fn settings_request_is_exactly_one_focused_plex6_event() {
        assert!(!VsrfConsumer::new().take_settings_request());
        let mut r = Region::new(PLEX6_TAG);
        let mut frame = VsrfFrame::default();
        r.poll(&mut frame);
        r.0[216..220].copy_from_slice(&3u32.to_le_bytes());
        let original = r.0;
        r.0[220..224].copy_from_slice(&1u32.to_le_bytes());
        // Requests survive a focused poll even without a new picture.
        assert!(!r.poll(&mut frame));
        assert!(unsafe { take_plex_settings(r.0.as_mut_ptr()) });
        assert!(!unsafe { take_plex_settings(r.0.as_mut_ptr()) });
        assert_eq!(r.0, original);
        r.0[220..224].copy_from_slice(&257u32.to_le_bytes());
        assert!(!unsafe { take_plex_settings(r.0.as_mut_ptr()) });
        assert_eq!(&r.0[220..224], &257u32.to_le_bytes());
    }

    #[test]
    fn settings_request_does_not_cross_session_or_focus_boundaries() {
        for field in [OFF_PRODUCER_STATE, OFF_VISIBLE, OFF_FOCUSED] {
            let mut r = Region::new(PLEX6_TAG);
            r.0[OFF_VISIBLE] = 1;
            r.0[OFF_FOCUSED] = 1;
            r.0[220] = 1;
            r.0[field] = 0;
            assert!(!unsafe { take_plex_settings(r.0.as_mut_ptr()) });
            r.0[field] = 1;
            assert!(!unsafe { take_plex_settings(r.0.as_mut_ptr()) });
        }
        for tag in [PLEX6_TAG, 0] {
            let mut r = Region::new(tag);
            let mut frame = VsrfFrame::default();
            for (visible, focused) in [(true, false), (false, true)] {
                r.poll(&mut frame);
                r.0[220] = 1;
                r.poll_with_focus(&mut frame, visible, focused);
                r.poll(&mut frame);
                assert!(!unsafe { take_plex_settings(r.0.as_mut_ptr()) });
                assert_eq!(r.0[220], u8::from(tag != PLEX6_TAG));
            }
        }
    }

    #[test]
    fn handoff_revokes_input_without_disconnect_or_frame_swap() {
        for tag in [PLEX6_TAG,0] {
            let mut r=Region::new(tag);
            r.0[OFF_FOCUSED]=1;
            r.0[OFF_VISIBLE]=1;
            r.0[220]=1;
            let mut expected=r.0;
            if tag==PLEX6_TAG {expected[OFF_FOCUSED]=0;expected[220]=0;}
            unsafe {release_input(r.0.as_mut_ptr(),false);}
            assert_eq!(r.0,expected);
            r.0[220]=1;
            if tag==PLEX6_TAG {expected[OFF_VISIBLE]=0;}
            unsafe {release_input(r.0.as_mut_ptr(),true);}
            assert_eq!(r.0,expected);
        }
    }
    #[test]
    fn plex_rect_and_video_diagnostics_have_disjoint_owners() {
        let mut r = Region::new(PLEX6_TAG);
        let stats = PlexStats { presented: 894, produced: 914, mode: 1 };
        for (offset, value) in [(208, stats.presented), (212, stats.produced), (216, stats.mode)] {
            r.0[offset..offset + 4].copy_from_slice(&value.to_le_bytes());
        }
        let original = r.0;
        let packed = 0xa5a4_abbc_1234_3333u64;
        unsafe { set_plex_rect(r.0.as_mut_ptr(), 4567, packed); }
        assert_eq!(&r.0[196..200], &4567u32.to_le_bytes());
        assert_eq!(&r.0[200..208], &packed.to_le_bytes());
        assert_eq!(unsafe { read_plex_stats(r.0.as_mut_ptr()) }, Some(stats));
        unsafe { set_plex_rect(r.0.as_mut_ptr(), 4567, 0); }
        assert_eq!(r.0, original);
        unsafe { set_plex_rect(r.0.as_mut_ptr(), 0, packed); }
        assert_eq!(r.0, original);
        unsafe { set_plex_rect(r.0.as_mut_ptr(), 4567, packed); }
        r.0[OFF_PRODUCER_STATE] = 0;
        unsafe { set_plex_rect(r.0.as_mut_ptr(), 4567, packed); }
        assert_eq!(&r.0[196..208], &[0; 12]);
        assert_eq!(unsafe { read_plex_stats(r.0.as_mut_ptr()) }, None);
    }

    #[test]
    fn unrelated_feed_extensions_are_never_modified() {
        for tag in [0, 0x1234_5678] {
            let mut r = Region::new(tag);
            r.0[196..224].fill(0x77);
            let original = r.0;
            unsafe {
                set_plex_rect(r.0.as_mut_ptr(), 1, 0x1234_5678_1234_5678);
                set_plex_rect(r.0.as_mut_ptr(), 0, 0);
                assert_eq!(read_plex_stats(r.0.as_mut_ptr()), None);
            }
            assert_eq!(r.0, original);
        }
    }

    #[test]
    fn plex6_newer_global_sequence_cannot_hide_the_next_front() {
        let mut r = Region::new(PLEX6_TAG);
        let mut out = VsrfFrame::default();
        r.slot(0, 2, 4, &[4; 16]);
        r.slot(2, 2, 5, &[5; 16]);
        // Model a reader that sampled a clean middle just before publication.
        r.0[OFF_PUBLISH_SEQ] = 5;
        assert!(r.poll(&mut out));
        assert_eq!(out.seq, 4);
        assert_eq!(out.bgra.as_slice(), &[4; 16]);
        r.0[OFF_MIDDLE] = 2 | 4;
        assert!(r.poll(&mut out));
        assert_eq!(out.seq, 5);
        assert_eq!(out.bgra.as_slice(), &[5; 16]);
        assert_eq!(r.0[OFF_CONSUMER_FRONT], 2);
        assert!(!r.poll(&mut out));
    }

    #[test]
    fn plex6_ignores_unpublished_front_and_accepts_slot_before_global_update() {
        let mut r = Region::new(PLEX6_TAG);
        let mut out = VsrfFrame::default();
        r.0[OFF_PUBLISH_SEQ] = 1;
        assert!(!r.poll(&mut out));
        assert!(out.bgra.is_empty());
        assert!(out.producer_running);
        assert_eq!(r.0[OFF_FOCUSED], 1);
        r.slot(2, 2, 2, &[42; 16]);
        r.0[OFF_MIDDLE] = 2 | 4;
        assert!(r.poll(&mut out));
        assert_eq!(out.seq, 2);
        r.0[OFF_PUBLISH_SEQ] = 2;
        assert!(!r.poll(&mut out));
    }

    #[test]
    fn generic_producers_keep_max_sequence_and_skip_row_padding() {
        for tag in [0, 0x1234_5678] {
            let mut r = Region::new(tag);
            let mut out = VsrfFrame::default();
            let pixels = [1,2,3,4, 9,9,9,9, 5,6,7,8, 9,9,9,9];
            r.slot(0, 1, 0, &pixels);
            r.0[OFF_PUBLISH_SEQ] = 3;
            assert!(r.poll(&mut out));
            assert_eq!(out.seq, 3);
            assert_eq!(out.bgra.as_slice(), &[1,2,3,4,5,6,7,8]);
            r.slot(2, 1, 4, &pixels);
            r.0[OFF_MIDDLE] = 2 | 4;
            assert!(r.poll(&mut out));
            assert_eq!(out.seq, 4);
            r.0[OFF_PUBLISH_SEQ] = 5;
            assert!(r.poll(&mut out));
            assert_eq!(out.seq, 5);
        }
    }
}
