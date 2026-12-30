use crate::{identity::Identity, session::Row, shell};
use std::{
    cell::RefCell,
    mem::size_of,
    ptr::{null, null_mut},
};
use windows_sys::{
    core::w,
    Win32::{
        Foundation::*,
        Graphics::Gdi::*,
        System::Registry::*,
        UI::{Controls::*, WindowsAndMessaging::*},
    },
};

#[derive(Default)]
struct Panel {
    rows: Vec<Row>,
    cell: i32,
    icon: i32,
    cols: usize,
    lines: usize,
    first: usize,
    hover: Option<usize>,
    dark: bool,
    tips: HWND,
    labels: Vec<Vec<u16>>,
}

thread_local! {static PANEL:RefCell<Panel>=RefCell::default();}

fn dark_taskbar() -> bool {
    let mut light = 0u32;
    let mut size = 4;
    unsafe {
        RegGetValueW(
            HKEY_CURRENT_USER,
            w!("Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
            w!("SystemUsesLightTheme"),
            RRF_RT_REG_DWORD,
            null_mut(),
            (&mut light as *mut u32).cast(),
            &mut size,
        );
    }
    light == 0
}

impl Panel {
    fn rect(&self, slot: usize) -> RECT {
        let left = (slot % self.cols) as i32 * self.cell;
        let top = (slot / self.cols) as i32 * self.cell;
        RECT {
            left,
            top,
            right: left + self.cell,
            bottom: top + self.cell,
        }
    }

    fn slot(&self, l: isize) -> Option<usize> {
        let (x, y) = (l as i16 as i32, (l >> 16) as i16 as i32);
        if self.rows.is_empty() || x < 0 || y < 0 {
            return None;
        }
        let (col, line) = ((x / self.cell) as usize, (y / self.cell) as usize);
        let slot = line * self.cols + col;
        (col < self.cols && line < self.lines && self.first + slot < self.rows.len()).then_some(slot)
    }

    fn visible(&self) -> impl Iterator<Item = &Row> {
        self.rows.iter().skip(self.first).take(self.lines * self.cols)
    }

    unsafe fn draw(&self, dc: HDC, area: RECT) {
        let (bg, hot, fg) = if self.dark {
            (0x242424, 0x414141, 0xffffff)
        } else {
            (0xf4f4f4, 0xdedede, 0x151515)
        };
        SetDCBrushColor(dc, bg);
        FillRect(dc, &area, GetStockObject(DC_BRUSH));
        if self.rows.is_empty() {
            let mut rect = area;
            SetTextColor(dc, fg);
            SetBkMode(dc, TRANSPARENT as i32);
            DrawTextW(
                dc,
                w!("暂无折叠图标"),
                -1,
                &mut rect,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE,
            );
        }
        let pad = (self.cell - self.icon) / 2;
        for (slot, row) in self.visible().enumerate() {
            let rect = self.rect(slot);
            if RectVisible(dc, &rect) == 0 {
                continue;
            }
            if self.hover == Some(slot) {
                SetDCBrushColor(dc, hot);
                FillRect(dc, &rect, GetStockObject(DC_BRUSH));
            }
            DrawIconEx(
                dc,
                rect.left + pad,
                rect.top + pad,
                row.icon.image.0,
                self.icon,
                self.icon,
                0,
                null_mut(),
                DI_NORMAL,
            );
        }
    }

    // A native tool per visible slot. Text buffers outlive the tooltip window.
    unsafe fn bind_tips(&mut self, h: HWND) {
        if !self.tips.is_null() {
            DestroyWindow(self.tips);
        }
        self.tips = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            TOOLTIPS_CLASSW,
            null(),
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
            0,
            0,
            0,
            0,
            h,
            null_mut(),
            null_mut(),
            null(),
        );
        if self.tips.is_null() {
            return;
        }
        SendMessageW(self.tips, TTM_SETMAXTIPWIDTH, 0, (self.cell * 8) as isize);
        self.labels = self
            .visible()
            .map(|r| {
                let mut label = r.icon.hint().to_owned();
                if let Some(group) = &r.rule.group {
                    label.push('\n');
                    label.push_str(group);
                }
                label.encode_utf16().chain([0]).collect()
            })
            .collect();
        for i in 0..self.labels.len() {
            // The Runtime can use classic common controls; omit the v6-only reserved field.
            let info = TTTOOLINFOW {
                cbSize: std::mem::offset_of!(TTTOOLINFOW, lpReserved) as u32,
                uFlags: TTF_SUBCLASS,
                hwnd: h,
                uId: i + 1,
                rect: self.rect(i),
                lpszText: self.labels[i].as_mut_ptr(),
                ..Default::default()
            };
            SendMessageW(self.tips, TTM_ADDTOOLW, 0, &info as *const _ as isize);
        }
    }
}

pub fn paint(h: HWND) {
    unsafe {
        let mut ps = PAINTSTRUCT::default();
        let dc = BeginPaint(h, &mut ps);
        PANEL.with_borrow(|p| p.draw(dc, ps.rcPaint));
        EndPaint(h, &ps);
    }
}
pub fn hit(l: isize) -> Option<Identity> {
    PANEL.with_borrow(|p| Some(p.rows[p.first + p.slot(l)?].icon.identity.clone()))
}
pub fn hover(h: HWND, point: Option<isize>) {
    PANEL.with_borrow_mut(|p| {
        let next = point.and_then(|l| p.slot(l));
        if p.hover != next {
            for i in [p.hover, next].into_iter().flatten() {
                unsafe {
                    InvalidateRect(h, &p.rect(i), 0);
                }
            }
            p.hover = next;
        }
    });
}
pub fn scroll(h: HWND, w: usize) {
    PANEL.with_borrow_mut(|p| {
        if p.rows.is_empty() {
            return;
        }
        let last = p.rows.len().div_ceil(p.cols).saturating_sub(p.lines);
        let delta = ((w >> 16) as i16).signum() as isize;
        let first = (p.first / p.cols).saturating_add_signed(-delta).min(last) * p.cols;
        if p.first != first {
            p.first = first;
            p.hover = None;
            unsafe {
                p.bind_tips(h);
                InvalidateRect(h, null(), 0);
            }
        }
    });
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
        ShowWindow(h, SW_HIDE);
    }
    let old = PANEL.take();
    if !old.tips.is_null() {
        unsafe {
            DestroyWindow(old.tips);
        }
    }
}

pub fn open(h: HWND, mut rows: Vec<Row>) {
    unsafe {
        InitCommonControls();
    }
    let (cell, icon) = shell::grid_metrics();
    let dark = dark_taskbar();
    for row in &mut rows {
        row.icon.prepare(icon, dark);
    }
    unsafe {
        let pos = cursor();
        let mut info = MONITORINFO {
            cbSize: size_of::<MONITORINFO>() as u32,
            ..Default::default()
        };
        let button = GetDlgItem(shell::notify_area(), 1502);
        let mut area = RECT::default();
        let anchored = !button.is_null() && IsWindowVisible(button) != 0 && GetWindowRect(button, &mut area) != 0;
        let anchor = if anchored {
            POINT {
                x: (area.left + area.right) / 2,
                y: (area.top + area.bottom) / 2,
            }
        } else {
            pos
        };
        GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mut info);
        let r = info.rcWork;
        let cols = if rows.is_empty() {
            3
        } else {
            (rows.len() as f64).sqrt().ceil() as usize
        };
        let cols = cols.min(((r.right - r.left) / cell).max(1) as usize);
        let lines = rows
            .len()
            .div_ceil(cols)
            .clamp(1, ((r.bottom - r.top) / cell).max(1) as usize);
        let (width, height) = (cols as i32 * cell, lines as i32 * cell);
        let x = anchor.x - width / 2;
        let y = if !anchored {
            pos.y - height
        } else {
            anchor.y - height / 2
        };
        let mut panel = Panel {
            rows,
            cell,
            icon,
            cols,
            lines,
            dark,
            ..Default::default()
        };
        panel.bind_tips(h);
        PANEL.set(panel);
        let x = x.min(r.right - width).max(r.left);
        let y = y.min(r.bottom - height).max(r.top);
        SetWindowPos(h, HWND_TOPMOST, x, y, width, height, SWP_SHOWWINDOW);
        SetForegroundWindow(h);
        InvalidateRect(h, null(), 0);
    }
}

#[cfg(test)]
#[path = "../test/grid.rs"]
mod tests;
