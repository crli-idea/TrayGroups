//! Windows 10 x64 Explorer toolbar adapter. Unknown layouts are read-only.
use crate::{identity::Identity, registration};
use std::{
    ffi::c_void,
    mem::size_of,
    ptr::{null, null_mut},
};
use windows_sys::{
    core::{w, GUID},
    Win32::{
        Foundation::*,
        System::{Diagnostics::Debug::ReadProcessMemory, Memory::*, Threading::*},
        UI::{Controls::*, Shell::*, WindowsAndMessaging::*},
    },
};

pub struct Handle(pub HANDLE);
impl Drop for Handle {
    fn drop(&mut self) {
        unsafe {
            CloseHandle(self.0);
        }
    }
}
pub struct Image(pub HICON);
impl Drop for Image {
    fn drop(&mut self) {
        if !self.0.is_null() {
            unsafe {
                DestroyIcon(self.0);
            }
        }
    }
}

pub struct Icon {
    pub identity: Identity,
    pub hidden: bool,
    pub verified: bool,
    pub version: u32,
    pub image: Image,
    pub label: String,
    pub overflow: bool,
}

pub fn owner_pid(h: HWND) -> u32 {
    let mut pid = 0;
    unsafe {
        GetWindowThreadProcessId(h, &mut pid);
    }
    pid
}
pub fn process(pid: u32) -> Option<(u64, String)> {
    unsafe {
        let p = Handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid));
        if p.0.is_null() {
            return None;
        }
        let mut t = [FILETIME::default(); 4];
        let mut path = vec![0u16; 32768];
        let mut len = path.len() as u32;
        if GetProcessTimes(p.0, &mut t[0], &mut t[1], &mut t[2], &mut t[3]) == 0
            || QueryFullProcessImageNameW(p.0, 0, path.as_mut_ptr(), &mut len) == 0
        {
            return None;
        }
        Some((
            (t[0].dwHighDateTime as u64) << 32 | t[0].dwLowDateTime as u64,
            String::from_utf16_lossy(&path[..len as usize]).to_lowercase(),
        ))
    }
}
pub fn alive(id: &Identity) -> bool {
    owner_pid(id.window as HWND) == id.pid
        && process(id.pid).is_some_and(|(time, path)| time == id.started && path == id.path)
}
fn class(h: HWND) -> String {
    let mut buf = [0u16; 256];
    let len = unsafe { GetClassNameW(h, buf.as_mut_ptr(), 256) };
    String::from_utf16_lossy(&buf[..len as usize]).to_lowercase()
}

#[repr(C)]
#[derive(Default)]
struct Entry {
    window: usize,
    id: u32,
    callback: u32,
    _pad: u32,
    version: u32,
    image: usize,
}
struct Reader {
    bar: HWND,
    p: Handle,
    button: *mut c_void,
}
impl Drop for Reader {
    fn drop(&mut self) {
        unsafe {
            VirtualFreeEx(self.p.0, self.button, 0, MEM_RELEASE);
        }
    }
}
fn message(h: HWND, msg: u32, w: usize, l: isize) -> Option<usize> {
    let mut value = 0;
    (unsafe { SendMessageTimeoutW(h, msg, w, l, SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &mut value) } != 0).then_some(value)
}
impl Reader {
    fn new(bar: HWND) -> Option<Self> {
        unsafe {
            let p = Handle(OpenProcess(PROCESS_VM_READ | PROCESS_VM_OPERATION, 0, owner_pid(bar)));
            if p.0.is_null() {
                return None;
            }
            let button = VirtualAllocEx(
                p.0,
                null(),
                size_of::<TBBUTTON>(),
                MEM_COMMIT | MEM_RESERVE,
                PAGE_READWRITE,
            );
            (!button.is_null()).then_some(Self { bar, p, button })
        }
    }
    // Only plain integer records are copied, never a pointer into our process.
    fn read<T: Default>(&self, ptr: *const c_void) -> Option<T> {
        let mut v = T::default();
        let mut got = 0;
        let ok = unsafe { ReadProcessMemory(self.p.0, ptr, (&mut v as *mut T).cast(), size_of::<T>(), &mut got) };
        (ok != 0 && got == size_of::<T>()).then_some(v)
    }
    fn at(&self, index: usize) -> Option<Icon> {
        if message(self.bar, TB_GETBUTTON, index, self.button as isize)? == 0 {
            return None;
        }
        let button: TBBUTTON = self.read(self.button)?;
        let e: Entry = self.read(button.dwData as *const _)?;
        let h = e.window as u32 as i32 as isize as HWND;
        let pid = owner_pid(h);
        if pid == 0
            || pid == unsafe { GetCurrentProcessId() }
            || e.callback < WM_USER
            || e.callback > 65535
            || e.version > 4
        {
            return None;
        }
        let (started, path) = process(pid)?;
        let mut cls = class(h);
        if cls.starts_with("atl:") {
            cls = "atl".into();
        }
        if cls.is_empty() || path.is_empty() || owner_pid(h) != pid {
            return None;
        }
        Some(Icon {
            identity: Identity {
                pid,
                started,
                window: h as usize,
                id: e.id,
                callback: e.callback,
                path,
                class: cls,
                guid: None,
            },
            hidden: button.fsState as u32 & TBSTATE_HIDDEN != 0,
            verified: false,
            version: e.version,
            image: Image(unsafe { CopyIcon(e.image as HICON) }),
            label: String::new(),
            overflow: unsafe { IsChild(overflow(), self.bar) != 0 },
        })
    }
}

pub fn overflow() -> HWND {
    unsafe { FindWindowW(w!("NotifyIconOverflowWindow"), null()) }
}
// A click inside Explorer's flyout does not necessarily deactivate it. Target
// only the taskbar's own window; never send Escape to the foreground app.
pub fn dismiss_overflow() -> Result<(), &'static str> {
    let h = overflow();
    if h.is_null() || unsafe { IsWindowVisible(h) } == 0 {
        return Ok(());
    }
    let pid = owner_pid(taskbar());
    if pid == 0 || pid != owner_pid(h) {
        return Err("unverified_overflow");
    }
    message(h, WM_KEYDOWN, 27, 1);
    if unsafe { IsWindowVisible(h) } != 0 {
        return Err("overflow_busy");
    }
    Ok(())
}
// Explorer already reports physical pixels, including its own scaling.
pub fn grid_metrics() -> (i32, i32) {
    let area = overflow();
    if !area.is_null() {
        let bar = unsafe { FindWindowExW(area, null_mut(), w!("ToolbarWindow32"), null()) };
        if !bar.is_null() && owner_pid(bar) == owner_pid(taskbar()) {
            let side = message(bar, TB_GETBUTTONSIZE, 0, 0).unwrap_or_default() as u16 as i32;
            let pad = message(bar, TB_GETPADDING, 0, 0).unwrap_or_default() as u16 as i32;
            if (20..=256).contains(&side) && (8..side).contains(&(side - pad)) {
                return (side, side - pad);
            }
        }
    }
    let icon = unsafe { GetSystemMetrics(SM_CXSMICON) }.max(16);
    (icon * 5 / 2, icon)
}

pub fn taskbar() -> HWND {
    unsafe { FindWindowW(w!("Shell_TrayWnd"), null()) }
}
pub fn notify_area() -> HWND {
    unsafe { FindWindowExW(taskbar(), null_mut(), w!("TrayNotifyWnd"), null()) }
}
unsafe extern "system" fn collect(h: HWND, ctx: LPARAM) -> i32 {
    if class(h) == "toolbarwindow32" && owner_pid(h) == owner_pid(taskbar()) {
        (*(ctx as *mut Vec<HWND>)).push(h);
    }
    1
}
pub fn scan(records: &[Identity]) -> Result<Vec<Icon>, &'static str> {
    let mut icons = buttons()?;
    registration::verify(&mut icons, records);
    Ok(icons)
}

pub fn buttons() -> Result<Vec<Icon>, &'static str> {
    let mut bars = Vec::<HWND>::new();
    for parent in [notify_area(), overflow()] {
        if !parent.is_null() {
            unsafe {
                EnumChildWindows(parent, Some(collect), (&mut bars as *mut Vec<HWND>) as isize);
            }
        }
    }
    if bars.is_empty() {
        return Err("unsupported_tray");
    }
    let mut icons = Vec::<Icon>::new();
    for bar in bars {
        let count = message(bar, TB_BUTTONCOUNT, 0, 0)
            .filter(|n| *n <= 512)
            .ok_or("toolbar_busy")?;
        if count == 0 {
            continue;
        }
        let reader = Reader::new(bar).ok_or("toolbar_unavailable")?;
        for i in 0..count {
            let Some(item) = reader.at(i) else { continue };
            if let Some(old) = icons.iter_mut().find(|v| v.identity == item.identity) {
                if old.hidden && !item.hidden {
                    *old = item;
                }
            } else {
                icons.push(item);
            }
        }
    }
    Ok(icons)
}

pub fn address(id: &Identity) -> Option<GUID> {
    match &id.guid {
        None => Some(GUID::default()),
        Some(g) => u128::from_str_radix(&g.replace('-', ""), 16).ok().map(GUID::from_u128),
    }
}
pub fn locate(id: &Identity) -> i32 {
    let Some(guid) = address(id) else { return -1 };
    let who = NOTIFYICONIDENTIFIER {
        cbSize: size_of::<NOTIFYICONIDENTIFIER>() as u32,
        hWnd: id.window as HWND,
        uID: id.id,
        guidItem: guid,
    };
    unsafe { Shell_NotifyIconGetRect(&who, &mut RECT::default()) }
}
pub fn set_hidden(icon: &Icon, hide: bool) -> bool {
    let id = &icon.identity;
    if !icon.verified || !alive(id) {
        return false;
    }
    let Some(guid) = address(id) else { return false };
    let data = NOTIFYICONDATAW {
        cbSize: size_of::<NOTIFYICONDATAW>() as u32,
        hWnd: id.window as HWND,
        uID: id.id,
        uFlags: NIF_STATE | if id.guid.is_some() { NIF_GUID } else { 0 },
        guidItem: guid,
        dwStateMask: NIS_HIDDEN,
        dwState: if hide { NIS_HIDDEN } else { 0 },
        ..Default::default()
    };
    unsafe { Shell_NotifyIconW(NIM_MODIFY, &data) != 0 }
}
