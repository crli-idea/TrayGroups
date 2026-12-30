use crate::{desktop::Monitor, image::Image, Result};
use native_dialog::wide;
use std::ptr::null_mut;
use windows_sys::{
    core::w,
    Win32::{
        Foundation::*,
        Graphics::Gdi::*,
        UI::{Controls::Dialogs::*, WindowsAndMessaging::*},
    },
};

pub const PICKING: usize = 2;
pub fn browse(owner: HWND) -> Result<Option<String>> {
    let mut path = vec![0u16; 32768];
    let mut dialog = OPENFILENAMEW {
        lStructSize: std::mem::size_of::<OPENFILENAMEW>() as u32,
        hwndOwner: owner,
        lpstrFilter: w!("图片文件\0*.jpg;*.jpeg;*.png;*.bmp\0"),
        lpstrFile: path.as_mut_ptr(),
        nMaxFile: path.len() as u32,
        Flags: OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER,
        ..Default::default()
    };
    unsafe {
        // The native picker runs a nested message loop. Allow shutdown while it is open.
        if SetTimer(owner, PICKING, 150, None) == 0 {
            return Err("无法启动文件选择器。");
        }
        crate::BROWSING.store(true, std::sync::atomic::Ordering::Release);
        let ok = GetOpenFileNameW(&mut dialog);
        crate::BROWSING.store(false, std::sync::atomic::Ordering::Release);
        let error = CommDlgExtendedError();
        KillTimer(owner, PICKING);
        if ok == 0 {
            return if error == 0 {
                Ok(None)
            } else {
                Err("无法打开图片选择器。")
            };
        }
    }
    let end = path.iter().position(|&v| v == 0).ok_or("路径过长。")?;
    String::from_utf16(&path[..end]).map(Some).map_err(|_| "图片路径无效。")
}

pub fn preview(owner: HWND, file: Option<&str>) -> Result<()> {
    unsafe {
        let h = GetDlgItem(owner, 20);
        let mut rect = RECT::default();
        GetClientRect(h, &mut rect);
        let bitmap = match file {
            Some(path) => Image::open(path)?.thumbnail(rect.right as u32, rect.bottom as u32)?,
            None => null_mut(),
        };
        let previous = SendMessageW(h, STM_SETIMAGE, IMAGE_BITMAP as usize, bitmap as isize);
        if previous != 0 {
            DeleteObject(previous as _);
        }
        // Static controls may keep a private bitmap copy when alpha is present.
        if !bitmap.is_null() && SendMessageW(h, STM_GETIMAGE, IMAGE_BITMAP as usize, 0) != bitmap as isize {
            DeleteObject(bitmap);
        }
    }
    Ok(())
}

#[derive(Default)]
pub struct Labels {
    windows: Vec<HWND>,
    font: HFONT,
    pub timer: usize,
}
impl Drop for Labels {
    fn drop(&mut self) {
        unsafe {
            if self.timer != 0 {
                KillTimer(null_mut(), self.timer);
            }
            for h in self.windows.drain(..) {
                DestroyWindow(h);
            }
            if !self.font.is_null() {
                DeleteObject(self.font);
            }
        }
    }
}
impl Labels {
    pub fn show(screens: &[Monitor]) -> Result<Self> {
        let mut labels = Self::default();
        unsafe {
            labels.font = CreateFontW(-80, 0, 0, 0, 700, 0, 0, 0, 1, 0, 0, 5, 0, w!("Segoe UI"));
            if labels.font.is_null() {
                return Err("无法创建屏幕标记。");
            }
            for (i, m) in screens.iter().filter(|m| m.online).enumerate() {
                let r = m.rect;
                let h = CreateWindowExW(
                    WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                    w!("Static"),
                    wide(&(i + 1).to_string()).as_ptr(),
                    WS_POPUP | WS_BORDER | 0x201, // SS_CENTER | SS_CENTERIMAGE
                    (r.left + r.right) / 2 - 76,
                    (r.top + r.bottom) / 2 - 56,
                    152,
                    112,
                    null_mut(),
                    null_mut(),
                    null_mut(),
                    null_mut(),
                );
                if h.is_null() {
                    return Err("无法标记显示器。");
                }
                labels.windows.push(h);
                SendMessageW(h, WM_SETFONT, labels.font as usize, 0);
                ShowWindow(h, SW_SHOWNOACTIVATE);
            }
            labels.timer = SetTimer(null_mut(), 0, 1800, None);
            if labels.timer == 0 {
                return Err("无法启动识别计时器。");
            }
        }
        Ok(labels)
    }
}
