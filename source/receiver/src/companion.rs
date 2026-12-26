// Plex6 0.2.6. Only the installed per-user player and prompt reader can run.
// No shell, PATH search, configurable command, login task or inherited handles.
// SPDX-License-Identifier: GPL-3.0-or-later
use super::{format, win32, String, Vec, vsrf::App};
use core::{ffi::c_void, mem::size_of, ptr::null};

type Handle = *mut c_void;
type Close = unsafe extern "system" fn(Handle) -> i32;
type Wait = unsafe extern "system" fn(Handle,u32) -> u32;
type Open = unsafe extern "system" fn(u32,i32,*const u16) -> Handle;
type Create = unsafe extern "system" fn(*const u16,*mut u16,*const c_void,*const c_void,
    i32,u32,*const c_void,*const u16,*const StartupInfo,*mut ProcessInfo) -> i32;

#[repr(C)]
struct StartupInfo {
    cb: u32,
    reserved: *mut u16, desktop: *mut u16, title: *mut u16,
    position_size_chars: [u32;6], fill: u32, flags: u32, show: u16, reserved_size: u16,
    reserved_bytes: *mut u8, stdio: [Handle;3],
}
#[repr(C)]
struct ProcessInfo { process: Handle, thread: Handle, pid: u32, tid: u32 }
const _: () = assert!(size_of::<StartupInfo>()==104 && size_of::<ProcessInfo>()==24);

pub(super) struct Child {
    process: Handle, wait: Wait, close: Close,
}
impl Child {
    pub(super) fn exited(&self) -> bool { unsafe { (self.wait)(self.process,0) != 258 } }
    pub(super) fn result(&self) -> Option<u32> {
        if !self.exited() { return None; }
        type ExitCode=unsafe extern "system" fn(Handle,*mut u32)->i32;
        let mut code=0;
        unsafe {
            let p=win32::resolve_proc("kernel32.dll","GetExitCodeProcess")?;
            let read=core::mem::transmute::<*const c_void,ExitCode>(p);
            if read(self.process,&mut code)==0 {return Some(0);}
        }
        Some(code)
    }
}
impl Drop for Child {
    fn drop(&mut self) { unsafe { (self.close)(self.process); } }
}

pub(super) enum Launch {
    Started(Child),
    Existing,
    Missing,
    WrongRunner,
    Busy,
    Failed,
}

fn wide(s: &str) -> Vec<u16> { s.encode_utf16().chain(core::iter::once(0)).collect() }

// VIper's sys::exe_dir() describes the guest game image. The desktop host can
// live on a different drive. Ask Windows for the current process image instead.
fn host_image() -> Option<String> {
    type Query = unsafe extern "system" fn(Handle,u32,*mut u16,*mut u32)->i32;
    let mut buf=[0u16;520];
    let mut n=buf.len() as u32;
    unsafe {
        let p=win32::resolve_proc("kernel32.dll","QueryFullProcessImageNameW")?;
        let query=core::mem::transmute::<*const c_void,Query>(p);
        // The Windows pseudo-handle -1 is the current process. Flags 0 = Win32 path.
        if query(-1isize as Handle,0,buf.as_mut_ptr(),&mut n)==0 { return None; }
    }
    let path=String::from_utf16(buf.get(..n as usize)?).ok()?;
    Some(path.strip_prefix(r"\\?\").unwrap_or(&path).into())
}

pub(crate) fn runner_dir() -> Option<String> {
    Some(host_image()?.rsplit_once('\\')?.0.into())
}

fn installed_runner(image:&str) -> Option<&str> {
    let (folder,name)=image.rsplit_once('\\')?;
    name.eq_ignore_ascii_case("vodka-continued.exe").then_some(folder)
}

fn installed_dir(local:&str, runner:&str) -> Option<String> {
    let base=local.trim_end_matches('\\');
    let b=base.as_bytes();
    if b.len()<4 || !b[0].is_ascii_alphabetic() || &b[1..3]!=b":\\" ||
        base[2..].contains(['/',':','"','\0']) ||
        base[3..].split('\\').any(|s|s.is_empty()||s=="."||s=="..") ||
        !runner.trim_end_matches('\\').eq_ignore_ascii_case(&format!("{base}\\vodka-continued")) {
        return None;
    }
    Some(format!("{base}\\Plex6"))
}

// VIper mods use the SDK's Win32 resolver. The process handle is used only to
// notice an early exit during startup and is released on success or cancellation.
macro_rules! api {
        ($name:literal,$t:ty) => {{
            let Some(p)= (unsafe { win32::resolve_proc("kernel32.dll",$name) }) else {return Launch::Failed;};
            unsafe { core::mem::transmute::<*const c_void,$t>(p) }
        }}
}
pub(super) fn request(allow_start:bool) -> Launch {
    let close=api!("CloseHandle",Close);
    let open_event=api!("OpenEventW",Open);
    let set=api!("SetEvent",unsafe extern "system" fn(Handle)->i32);
    let signal=unsafe{ open_event(2,0,wide("Local\\Plex6-Cast-0.2").as_ptr()) };
    if !signal.is_null() {
        let ok=unsafe{ set(signal) };
        unsafe{ close(signal); }
        return if ok!=0 {Launch::Existing} else {Launch::Failed};
    }
    let open_mutex=api!("OpenMutexW",Open);
    let singleton=unsafe{open_mutex(0x0010_0000,0,wide("Local\\Plex6-Player-0.2").as_ptr())};
    if !singleton.is_null() {
        unsafe{ close(singleton); }
        return Launch::Existing;
    }
    if !allow_start {return Launch::Busy;}
    launch_installed(false, App::Plex)
}

pub(super) fn request_app(app:App, allow_start:bool) -> Launch {
    match app {
        App::Plex => request(allow_start),
        App::Digamma if !allow_start => Launch::Existing,
        App::Digamma => launch_installed(false,app),
    }
}

pub(super) fn inspect_prompt() -> Option<Child> {
    if let Launch::Started(child)=launch_installed(true, App::Plex) {Some(child)} else {None}
}

fn launch_installed(prompt:bool, app: App) -> Launch {
    let close=api!("CloseHandle",Close);
    let Some(image)=host_image() else { return Launch::Failed; };
    let Some(runner)=installed_runner(&image) else {return Launch::WrongRunner;};
    let get_env=api!("GetEnvironmentVariableW",unsafe extern "system" fn(*const u16,*mut u16,u32)->u32);
    let mut buf=[0u16;260];
    let n=unsafe{get_env(wide("LOCALAPPDATA").as_ptr(),buf.as_mut_ptr(),buf.len() as u32)} as usize;
    if n==0||n>=buf.len(){return Launch::Failed;}
    let Ok(local)=String::from_utf16(&buf[..n]) else {return Launch::Failed;};
    let Some(folder)=installed_dir(&local,runner) else {return Launch::WrongRunner;};
    let (folder,name)=match app {
        App::Plex => (folder,if prompt {"Plex6Prompt.exe"} else {"Plex6.exe"}),
        App::Digamma => (format!("{runner}\\mods\\Digamma-Desktop"),"DigammaTV.exe"),
    };
    let file=format!("{folder}\\{name}");
    let path=wide(&file);
    let dir=wide(&folder);
    let attrs=api!("GetFileAttributesW",unsafe extern "system" fn(*const u16)->u32);
    // Refuse a redirected installation or an existing, unrecognized TV file.
    if unsafe{attrs(dir.as_ptr())}&0x410!=0x10 || unsafe{attrs(path.as_ptr())}&0x410!=0 {
        return Launch::Missing;
    }
    if app==App::Digamma && unsafe{attrs(wide(&format!("{runner}\\mods")).as_ptr())}&0x410!=0x10 {
        return Launch::Missing;
    }
    let surface=wide(&format!("{runner}\\{}",app.surface()));
    if !prompt && unsafe{attrs(surface.as_ptr())}!=u32::MAX {return Launch::Busy;}
    let get_pid=api!("GetCurrentProcessId",unsafe extern "system" fn()->u32);
    let pid=unsafe{get_pid()};
    let mut args=if prompt {wide(&format!("\"{file}\" {pid}"))}
        else if app==App::Digamma {wide(&format!("\"{file}\" --tv {pid}"))}
        else {wide(&format!("\"{file}\" --from-tv {pid}"))};
    let create=api!("CreateProcessW",Create);
    let wait=api!("WaitForSingleObject",Wait);
    let mut start:StartupInfo=unsafe{core::mem::zeroed()};
    start.cb=size_of::<StartupInfo>() as u32;
    start.flags=1;  // STARTF_USESHOWWINDOW
    start.show=if prompt || app==App::Digamma {0} else {7}; // SW_HIDE or SW_SHOWMINNOACTIVE
    let mut pi:ProcessInfo=unsafe{core::mem::zeroed()};
    // Explicit executable path and working directory. No user-supplied arguments.
    if unsafe{ create(path.as_ptr(),args.as_mut_ptr(),null(),null(),0,0,null(),dir.as_ptr(),&start,&mut pi) }==0 {
        return Launch::Failed;
    }
    unsafe{ close(pi.thread); }
    Launch::Started(Child { process:pi.process, wait, close })
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn windows_runner_is_independent_of_guest_location() {
        let host=r"C:\Fixtures\Test user\AppData\Local\vodka-continued\Vodka-Continued.exe";
        let guest=r"D:\Games\game_scarlett_master.exe";
        let local=r"C:\Fixtures\Test user\AppData\Local";
        assert_eq!(installed_dir(local,installed_runner(host).unwrap()).unwrap(),format!("{local}\\Plex6"));
        assert!(installed_runner(guest).is_none());
        assert!(installed_runner(r"C:\Games\other.exe").is_none());
        assert!(installed_dir(local,installed_runner(r"D:\Games\vodka-continued.exe").unwrap()).is_none());
    }
    #[test]
    fn query_matches_windows_current_directory_of_executable() {
        extern crate std;
        let actual=std::env::current_exe().unwrap();
        assert_eq!(runner_dir().unwrap(),actual.parent().unwrap().to_str().unwrap());
    }
    #[test]
    fn companion_is_fixed_and_local_to_this_runner() {
        let dir=r"C:\Fixtures\Test user\AppData\Local";
        assert_eq!(installed_dir(dir,&format!("{dir}\\Vodka-Continued\\")).unwrap(),format!("{dir}\\Plex6"));
        assert!(installed_dir(dir,r"D:\Game").is_none());
        for s in ["",r"\\server\share","relative",r"C:\local\..\other","X:\\bad\"path",r"C:\local:other"] {
            assert!(installed_dir(s,&format!("{s}\\vodka-continued")).is_none());
        }
    }
}
