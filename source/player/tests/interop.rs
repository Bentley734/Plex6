extern crate alloc;
mod upstream;
use upstream::*;
use std::os::windows::{ffi::OsStrExt, fs::OpenOptionsExt, io::AsRawHandle};
use std::ffi::c_void;
type H = *mut c_void;
#[link(name="tvcheck",kind="raw-dylib")]
extern "C" {
    fn tv_open(dir:*const u16)->i32;
    fn tv_publish(bgra:*const u8)->i32;
    fn tv_connected()->i32;
    fn tv_focused()->i32;
    fn tv_close();
}
#[link(name="kernel32")]
extern "system" {
    fn CreateFileMappingW(f:H,sec:H,mode:u32,h:u32,l:u32,name:*const u16)->H;
    fn MapViewOfFile(m:H,access:u32,a:u32,b:u32,len:usize)->*mut u8;
    fn UnmapViewOfFile(ptr:*mut u8)->i32;
    fn CloseHandle(h:H)->i32;
}
fn main() {
    let dir=std::env::current_dir().unwrap();
    let wide:Vec<u16>=dir.as_os_str().encode_wide().chain([0]).collect();
    let path=dir.join("tv_surface.shm");
    unsafe {
        assert_eq!(tv_open(wide.as_ptr()),1);
        let file=std::fs::OpenOptions::new().read(true).write(true).share_mode(7).open(&path).unwrap();
        let mapping=CreateFileMappingW(file.as_raw_handle(),std::ptr::null_mut(),4,0,0,std::ptr::null());
        assert!(!mapping.is_null());
        let base=MapViewOfFile(mapping,0xf001f,0,0,0);
        assert!(!base.is_null());
        let header=parse_vsrf_header(std::slice::from_raw_parts(base,4096)).unwrap();
        assert_eq!(header.region_size,file.metadata().unwrap().len());
        assert_eq!((header.max_width,header.max_height),(960,540));
        let mut frame=VsrfFrame::default();
        let mut rgba=vec![0u8;960*540*4];
        assert!(!poll_vsrf_region(base,&header,12345,960,540,true,true,0,&mut frame));
        assert_eq!((tv_connected(),tv_focused()),(1,1));
        let mut old=0;
        for i in 1..=17u64 {
            for (k,px) in rgba.chunks_exact_mut(4).enumerate() {
                px.copy_from_slice(&[i as u8, (k/960) as u8, (k%960) as u8,255]);
            }
            rgba[..4].copy_from_slice(&[0,0,255,255]);
            rgba[4..8].copy_from_slice(&[0,255,0,255]);
            rgba[(540*960-1)*4..].copy_from_slice(&[255,0,0,255]);
            assert_eq!(tv_publish(rgba.as_ptr()),1);
            if i%4==0 {continue}
            assert!(poll_vsrf_region(base,&header,12345+i,960,540,true,false,old,&mut frame));
            assert_eq!((frame.seq,frame.width,frame.height,frame.producer_running),(i,960,540,true));
            assert!(frame.bgra==rgba);
            assert_eq!(tv_focused(),0);
            assert!(!poll_vsrf_region(base,&header,12345+i,960,540,true,true,i,&mut frame));
            assert_eq!(tv_focused(),1);
            old=i;
        }
        tv_close();
        assert!(!poll_vsrf_region(base,&header,12400,960,540,true,false,old,&mut frame));
        assert!(!frame.producer_running);
        assert_ne!(UnmapViewOfFile(base),0);
        assert_ne!(CloseHandle(mapping),0);
        drop(file);
        assert!(!path.exists());
        println!("PASS: Original Rust parser and reader accepted 17 C publications, 13 full BGRA comparisons, 4 skips, focus, no duplicates, clean shutdown.");
    }
}
