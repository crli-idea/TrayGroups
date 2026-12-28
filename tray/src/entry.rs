use crate::{
    panel,
    session::{Result, Session},
    shell::Image,
};
use std::{
    mem::size_of,
    ptr::{null, null_mut},
};
use windows_sys::{
    core::w,
    Win32::{
        Foundation::*,
        System::LibraryLoader::GetModuleHandleW,
        UI::{Shell::*, WindowsAndMessaging::*},
    },
};

const CALLBACK: u32 = WM_APP + 1;
const ICON_ID: u32 = 1;
const NIN_KEYSELECT: u32 = NIN_SELECT + 1;
pub const EXIT: u32 = WM_APP + 2;
pub const INBOX: u32 = WM_APP + 3;
pub const HIDE: u32 = WM_APP + 4;
pub const RESTART: u32 = WM_APP + 5;
pub const TOGGLE_PANEL: u32 = WM_APP + 6;
pub const OPEN_MENU: u32 = WM_APP + 7;
thread_local! {
    static CREATED: u32 = unsafe { RegisterWindowMessageW(w!("TaskbarCreated")) };
}

unsafe extern "system" fn proc(h: HWND, msg: u32, w: usize, l: isize) -> isize {
    match msg {
        CALLBACK => {
            // Explorer can send directly to WndProc without a queued MSG.
            // Decode here, but never scan Explorer or open a menu inside its call.
            if (l as u32 >> 16) == ICON_ID {
                let action = match l as u16 as u32 {
                    NIN_SELECT | NIN_KEYSELECT => TOGGLE_PANEL,
                    WM_CONTEXTMENU => OPEN_MENU,
                    _ => return 0,
                };
                PostMessageW(h, action, 0, 0);
            }
            0
        }
        INBOX | EXIT | RESTART | TOGGLE_PANEL | OPEN_MENU => {
            // A popup menu has its own message loop. Resume on the main loop
            // instead of swallowing a stop or trying to reenter the session.
            EndMenu();
            PostMessageW(h, msg, w, l);
            0
        }
        m if m != 0 && CREATED.with(|id| *id == m) => {
            PostMessageW(h, RESTART, 0, 0);
            0
        }
        WM_PAINT => {
            panel::paint(h);
            0
        }
        WM_ACTIVATE if w as u16 == 0 => {
            PostMessageW(h, HIDE, 0, 0);
            0
        }
        WM_CLOSE | WM_ENDSESSION if msg == WM_CLOSE || w != 0 => {
            PostMessageW(h, EXIT, 0, 0);
            0
        }
        WM_QUERYENDSESSION => 1,
        _ => DefWindowProcW(h, msg, w, l),
    }
}

fn logo() -> Image {
    // Opaque teal tile with a white T; CreateIcon takes bottom-up BGRA pixels.
    let mut pixels = [0xff238e7bu32; 32 * 32];
    for y in 0..32 {
        for x in 0..32 {
            if ((21..26).contains(&y) && (5..27).contains(&x)) || ((5..26).contains(&y) && (13..19).contains(&x)) {
                pixels[y * 32 + x] = 0xffffffff;
            }
        }
    }
    Image(unsafe { CreateIcon(null_mut(), 32, 32, 1, 32, [0u8; 128].as_ptr(), pixels.as_ptr().cast()) })
}

pub struct Entry {
    pub hwnd: HWND,
    image: Image,
}
impl Entry {
    pub fn new() -> Result<Self> {
        unsafe {
            let instance = GetModuleHandleW(null());
            let class = WNDCLASSW {
                style: CS_DBLCLKS,
                lpfnWndProc: Some(proc),
                hInstance: instance,
                hCursor: LoadCursorW(null_mut(), IDC_ARROW),
                lpszClassName: w!("RustBase.Tray.Panel"),
                ..Default::default()
            };
            if RegisterClassW(&class) == 0 {
                return Err("register_class");
            }
            let hwnd = CreateWindowExW(
                WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                class.lpszClassName,
                w!("TrayGroups · 分组"),
                WS_POPUP | WS_BORDER,
                0,
                0,
                0,
                0,
                null_mut(),
                null_mut(),
                instance,
                null(),
            );
            if hwnd.is_null() {
                return Err("create_window");
            }
            Ok(Self { hwnd, image: logo() })
        }
    }
    fn data(&self) -> NOTIFYICONDATAW {
        let mut n = NOTIFYICONDATAW {
            cbSize: size_of::<NOTIFYICONDATAW>() as u32,
            hWnd: self.hwnd,
            uID: ICON_ID,
            uCallbackMessage: CALLBACK,
            hIcon: self.image.0,
            uFlags: NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP,
            ..Default::default()
        };
        for (dest, c) in n
            .szTip
            .iter_mut()
            .zip("TrayGroups · 左键分组 / 右键管理".encode_utf16())
        {
            *dest = c;
        }
        n
    }
    pub fn register(&self) -> bool {
        let mut n = self.data();
        unsafe {
            if Shell_NotifyIconW(NIM_ADD, &n) == 0 && Shell_NotifyIconW(NIM_MODIFY, &n) == 0 {
                return false;
            }
            n.Anonymous.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &n) != 0
        }
    }
}
impl Drop for Entry {
    fn drop(&mut self) {
        unsafe {
            Shell_NotifyIconW(NIM_DELETE, &self.data());
            DestroyWindow(self.hwnd);
        }
    }
}

fn add(menu: HMENU, flags: u32, id: usize, title: &str) {
    let s: Vec<_> = title.replace('&', "&&").encode_utf16().chain([0]).collect();
    unsafe {
        AppendMenuW(menu, flags, id, s.as_ptr());
    }
}
pub fn menu(h: HWND, state: &mut Session) -> Result<bool> {
    panel::close(h);
    let rows = state.rows().unwrap_or_default();
    let popup = group_kit::ui::windows::menu::Popup::new();
    let mut dynamic = crate::menu::Actions::load().ok();
    if let Some((actions, groups)) = &mut dynamic {
        actions.fill(&popup, groups)
    }
    let choice = unsafe {
        let menu = popup.0;
        let icons = CreatePopupMenu();
        for (i, row) in rows.iter().enumerate() {
            let grouped = row.rule.group.is_some();
            let disabled = !row.icon.verified
                || row.rule.key.is_none()
                || (row.icon.hidden && !state.owned.contains(&row.icon.identity));
            let flags = if disabled {
                MF_GRAYED
            } else if grouped {
                MF_CHECKED
            } else {
                MF_STRING
            };
            let name = row.icon.label.lines().next().unwrap_or_default();
            add(icons, flags, i + 100, &format!("{} · {}", name, row.icon.identity.id));
        }
        add(menu, MF_POPUP, icons as usize, "设置分组");
        add(
            menu,
            0,
            1,
            if state.paused {
                "恢复折叠"
            } else {
                "恢复全部并暂停"
            },
        );
        add(menu, 0, 2, "重新读取分组并刷新");
        add(menu, 0, 3, "停止托盘插件并恢复图标");
        if let Some((actions, _)) = &mut dynamic {
            actions.exit(&popup)
        }
        let pt = panel::cursor();
        SetForegroundWindow(h);
        let choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, null());
        PostMessageW(h, WM_NULL, 0, 0);
        choice
    };
    if dynamic.is_some_and(|(a, _)| a.invoke(choice as usize)) {
        return Ok(false);
    }
    match choice {
        0 => return Ok(false),
        1 => state.paused = !state.paused,
        2 => return state.refresh().map(|_| false),
        3 => return Ok(true),
        n if n >= 100 && (n as usize - 100) < rows.len() => {
            let r = &rows[(n - 100) as usize];
            panel::edit(h, r)?;
            return Ok(false);
        }
        _ => (),
    }
    state.sync()?;
    Ok(false)
}
