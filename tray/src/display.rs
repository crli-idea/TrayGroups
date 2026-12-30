//! Prepare copies for the two views only. A display fallback must never change
//! which icon receives clicks or is restored when the session ends.
use crate::shell::{Icon, Image};
use std::{mem::size_of, ptr::null_mut};
use windows_sys::Win32::{
    Graphics::Gdi::*,
    UI::{Shell::ExtractIconExW, WindowsAndMessaging::*},
};

impl Icon {
    pub fn program(&self) -> &str {
        self.identity.path.rsplit('\\').next().unwrap_or_default()
    }

    pub fn hint(&self) -> &str {
        if self.label.trim().is_empty() {
            self.program()
        } else {
            self.label.trim()
        }
    }

    pub fn prepare(&mut self, size: i32, dark: bool) {
        unsafe {
            if self.image.0.is_null() {
                let path: Vec<_> = self.identity.path.encode_utf16().chain([0]).collect();
                ExtractIconExW(path.as_ptr(), 0, &mut self.image.0, null_mut(), 1);
                if self.image.0.is_null() {
                    self.image = Image(CopyIcon(LoadIconW(null_mut(), IDI_APPLICATION)));
                }
            }
            if let Some(icon) = contrast_badge(self.image.0, size, dark) {
                self.image = icon;
            }
        }
    }
}

// Compare visible ink on white and black. Only low contrast glyphs need a backing;
// a regular multicolour icon retains its original alpha and artwork.
unsafe fn contrast_badge(icon: HICON, size: i32, dark: bool) -> Option<Image> {
    let dc = CreateCompatibleDC(null_mut());
    if dc.is_null() {
        return None;
    }
    let mut bits = null_mut();
    let info = BITMAPINFO {
        bmiHeader: BITMAPINFOHEADER {
            biSize: size_of::<BITMAPINFOHEADER>() as u32,
            biWidth: size,
            biHeight: -size,
            biPlanes: 1,
            biBitCount: 32,
            ..Default::default()
        },
        ..Default::default()
    };
    let color = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &mut bits, null_mut(), 0);
    if color.is_null() {
        DeleteDC(dc);
        return None;
    }
    let prev = SelectObject(dc, color);
    let coverage = |bg| {
        PatBlt(dc, 0, 0, size, size, if bg == 0 { BLACKNESS } else { WHITENESS });
        DrawIconEx(dc, 0, 0, icon, size, size, 0, null_mut(), DI_NORMAL);
        GdiFlush();
        std::slice::from_raw_parts(bits.cast::<u8>(), (size * size * 4) as usize)
            .as_chunks::<4>()
            .0
            .iter()
            .filter(|p| p[..3].iter().any(|v| v.abs_diff(bg) > 64))
            .count()
    };
    let (white, black) = (coverage(255), coverage(0));
    let needs_plate = if dark { black * 3 < white } else { white * 3 < black };
    if needs_plate {
        let pad = (size / 9).max(1);
        let brush = CreateSolidBrush(if dark { 0x00eeeae6 } else { 0x005b4734 });
        FillRect(
            dc,
            &windows_sys::Win32::Foundation::RECT {
                left: 0,
                top: 0,
                right: size,
                bottom: size,
            },
            brush,
        );
        DeleteObject(brush);
        DrawIconEx(
            dc,
            pad,
            pad,
            icon,
            size - 2 * pad,
            size - 2 * pad,
            0,
            null_mut(),
            DI_NORMAL,
        );
        GdiFlush();
        let radius = (size / 5).max(2);
        for (i, p) in std::slice::from_raw_parts_mut(bits.cast::<u32>(), (size * size) as usize)
            .iter_mut()
            .enumerate()
        {
            let d = |x: i32| (radius - 1 - x.min(size - 1 - x)).max(0);
            let (x, y) = (d(i as i32 % size), d(i as i32 / size));
            if x * x + y * y >= radius * radius {
                *p = 0;
            } else {
                *p |= 0xff000000;
            }
        }
    }
    SelectObject(dc, prev);
    DeleteDC(dc);
    let mut result = null_mut();
    if needs_plate {
        let mask = CreateBitmap(size, size, 1, 1, std::ptr::null());
        if !mask.is_null() {
            result = CreateIconIndirect(&ICONINFO {
                fIcon: 1,
                hbmColor: color,
                hbmMask: mask,
                ..Default::default()
            });
            DeleteObject(mask);
        }
    }
    DeleteObject(color);
    (!result.is_null()).then_some(Image(result))
}
