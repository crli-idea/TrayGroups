use crate::{
    identity::Identity,
    session::{Result, Row, Session},
};
use std::{cell::RefCell, mem::size_of, ptr::null_mut};
use windows_sys::core::w;
use windows_sys::Win32::{
    Foundation::*,
    Graphics::Gdi::*,
    UI::{
        Controls::{EM_SETLIMITTEXT, EM_SETSEL},
        HiDpi::GetDpiForWindow,
        Input::KeyboardAndMouse::SetFocus,
        WindowsAndMessaging::*,
    },
};

const WIDTH: i32 = 404;
const ROW: i32 = 72;
const HEADER: i32 = 28;
struct Tile {
    row: Row,
    x: i32,
    y: i32,
    heading: bool,
}
#[derive(Default)]
struct Panel {
    tiles: Vec<Tile>,
    editing: Option<(Identity, String)>,
    scale: i32,
    scroll: i32,
    limit: i32,
}
thread_local! {static PANEL:RefCell<Panel>=RefCell::default();}

fn label(dc: HDC, text: &str, mut rect: RECT, style: u32) {
    let s: Vec<_> = text.encode_utf16().collect();
    unsafe {
        DrawTextW(
            dc,
            s.as_ptr(),
            s.len() as i32,
            &mut rect,
            style | DT_NOPREFIX | DT_END_ELLIPSIS | DT_SINGLELINE | DT_VCENTER,
        );
    }
}

impl Panel {
    fn arrange(&mut self, rows: Vec<Row>) -> i32 {
        let mut y = 8;
        let mut col = 0;
        let mut previous = None;
        self.tiles.clear();
        for row in rows {
            let heading = previous != row.rule.group || self.tiles.is_empty();
            if heading || col == 4 {
                if col != 0 {
                    y += ROW;
                }
                col = 0;
            }
            if heading {
                y += HEADER;
            }
            previous = row.rule.group.clone();
            self.tiles.push(Tile {
                row,
                x: 10 + col * 96,
                y,
                heading,
            });
            col += 1;
        }
        y + ROW + 8
    }
    fn px(&self, n: i32) -> i32 {
        n * self.scale / 96
    }
    fn draw(&self, dc: HDC, rect: RECT) {
        unsafe {
            FillRect(dc, &rect, GetSysColorBrush(COLOR_WINDOW));
            let font = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
            SetBkMode(dc, TRANSPARENT as i32);
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            if self.tiles.is_empty() {
                if self.editing.is_some() {
                    label(
                        dc,
                        "输入组名，回车折叠 · 清空取消分组 · Esc 放弃",
                        RECT {
                            bottom: self.px(36),
                            ..rect
                        },
                        DT_CENTER,
                    );
                } else {
                    label(dc, "还没有折叠的图标 · 右键 T 管理", rect, DT_CENTER);
                }
            }
            for t in &self.tiles {
                let y = t.y - self.scroll;
                if self.px(y + ROW) < 0 || self.px(y - HEADER) > rect.bottom {
                    continue;
                }
                if t.heading {
                    SetTextColor(dc, 0x00796416);
                    label(
                        dc,
                        t.row.rule.group.as_deref().unwrap_or("待恢复"),
                        RECT {
                            left: self.px(16),
                            top: self.px(y - HEADER),
                            right: rect.right - 8,
                            bottom: self.px(y),
                        },
                        DT_LEFT,
                    );
                    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
                }
                let image = t.row.icon.image.0;
                if !image.is_null() {
                    DrawIconEx(
                        dc,
                        self.px(t.x + 34),
                        self.px(y + 6),
                        image,
                        self.px(28),
                        self.px(28),
                        0,
                        null_mut(),
                        DI_NORMAL,
                    );
                }
                let name = t
                    .row
                    .icon
                    .label
                    .lines()
                    .next()
                    .unwrap_or_default()
                    .trim_end_matches(".exe");
                label(
                    dc,
                    name,
                    RECT {
                        left: self.px(t.x + 4),
                        right: self.px(t.x + 92),
                        top: self.px(y + 36),
                        bottom: self.px(y + 63),
                    },
                    DT_CENTER,
                );
            }
            SelectObject(dc, font);
        }
    }
}
pub fn paint(window: HWND) {
    unsafe {
        let mut ps = PAINTSTRUCT::default();
        let mut rect = RECT::default();
        GetClientRect(window, &mut rect);
        let dc = BeginPaint(window, &mut ps);
        PANEL.with_borrow(|p| p.draw(dc, rect));
        EndPaint(window, &ps);
    }
}
pub fn hit(l: isize) -> Option<Identity> {
    PANEL.with_borrow(|p| {
        let x = l as i16 as i32;
        let y = (l >> 16) as i16 as i32;
        p.tiles
            .iter()
            .find(|tile| {
                let top = tile.y - p.scroll;
                (p.px(tile.x)..p.px(tile.x + 96)).contains(&x) && (p.px(top)..p.px(top + ROW)).contains(&y)
            })
            .map(|t| t.row.icon.identity.clone())
    })
}
pub fn scroll(h: HWND, w: usize) {
    PANEL.with_borrow_mut(|p| {
        p.scroll = (p.scroll - ((w >> 16) as i16 as i32).signum() * ROW).clamp(0, p.limit);
    });
    unsafe {
        InvalidateRect(h, null_mut(), 0);
    }
}
pub fn cursor() -> POINT {
    let mut pos = POINT::default();
    unsafe {
        GetCursorPos(&mut pos);
    }
    pos
}
pub fn close(h: HWND) {
    unsafe {
        let input = GetDlgItem(h, 10);
        if !input.is_null() {
            DestroyWindow(input);
        }
        ShowWindow(h, SW_HIDE);
    }
    PANEL.with_borrow_mut(|p| {
        p.tiles.clear();
        p.editing = None;
    });
}
pub fn edit(h: HWND, row: &Row) -> Result<()> {
    let key = row.rule.key.clone().ok_or("ambiguous")?;
    let name: Vec<_> = row
        .rule
        .group
        .as_deref()
        .unwrap_or("隐藏")
        .encode_utf16()
        .chain([0])
        .collect();
    open(h, vec![]);
    let (x, y, width, height) = PANEL.with_borrow(|p| (p.px(12), p.px(40), p.px(WIDTH - 24), p.px(26)));
    unsafe {
        let input = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            w!("EDIT"),
            name.as_ptr(),
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL as u32,
            x,
            y,
            width,
            height,
            h,
            10usize as HMENU,
            GetWindowLongPtrW(h, GWLP_HINSTANCE) as HINSTANCE,
            null_mut(),
        );
        if input.is_null() {
            close(h);
            return Err("group_edit");
        }
        PANEL.with_borrow_mut(|p| p.editing = Some((row.icon.identity.clone(), key)));
        SendMessageW(input, EM_SETLIMITTEXT, 48, 0);
        SendMessageW(input, EM_SETSEL, 0, -1);
        SetFocus(input);
        InvalidateRect(h, null_mut(), 1);
    }
    Ok(())
}
pub fn apply(h: HWND, state: &mut Session) -> Result<()> {
    let Some((id, key)) = PANEL.with_borrow_mut(|p| p.editing.take()) else {
        return Ok(());
    };
    let mut text = [0u16; 100];
    let n = unsafe { GetWindowTextW(GetDlgItem(h, 10), text.as_mut_ptr(), 100) };
    close(h);
    let value = String::from_utf16_lossy(&text[..n as usize]);
    state.assign(&key, value.trim(), Some(&id))
}
pub fn open(h: HWND, rows: Vec<Row>) {
    unsafe {
        let pos = cursor();
        let mut info = MONITORINFO {
            cbSize: size_of::<MONITORINFO>() as u32,
            ..Default::default()
        };
        GetMonitorInfoW(MonitorFromPoint(pos, MONITOR_DEFAULTTONEAREST), &mut info);
        let r = info.rcWork;
        let (width, height) = PANEL.with_borrow_mut(|p| {
            p.scale = GetDpiForWindow(h).max(96) as i32;
            p.scroll = 0;
            let full = p.arrange(rows);
            let view = full.min(((r.bottom - r.top - 28) * 96 / p.scale).clamp(100, 560));
            p.limit = full - view;
            (p.px(WIDTH), p.px(view))
        });
        let x = (pos.x - width / 2).min(r.right - width - 8).max(r.left);
        let y = (pos.y - height - 12).min(r.bottom - height - 8).max(r.top);
        SetWindowPos(h, HWND_TOPMOST, x, y, width, height, SWP_SHOWWINDOW);
        SetForegroundWindow(h);
        InvalidateRect(h, null_mut(), 0);
    }
}
