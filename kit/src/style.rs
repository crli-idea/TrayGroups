//! Lightweight native styling for the standalone update service.
use super::ui::windows::{read, wide, Window};
use windows_sys::Win32::{
    Foundation::*,
    Graphics::Gdi::*,
    UI::{Controls::*, Shell::*, WindowsAndMessaging::*},
};
const INK: u32 = 0x413529;
const MUTED: u32 = 0x817263;
const ACCENT: u32 = 0xb75e00;
const WHITE: u32 = 0xffffff;
pub fn attach(w: &Window) {
    unsafe {
        SetWindowSubclass(w.hwnd, Some(paint), 1, 0);
    }
}
pub fn button(w: &Window, id: u16, label: &str) {
    w.add(id, "BUTTON", label, WS_TABSTOP | BS_OWNERDRAW as u32);
}
unsafe fn button_face(d: &DRAWITEMSTRUCT, dpi: i32) {
    let dc = d.hDC;
    let id = d.CtlID;
    let primary = matches!(id, 407 | 401);
    let disabled = d.itemState & ODS_DISABLED != 0;

    let (bg, fg) = if disabled {
        (0xf6f5f4, 0xaaa29a)
    } else if d.itemState & ODS_SELECTED != 0 {
        (0x954900, WHITE)
    } else if primary {
        (ACCENT, WHITE)
    } else {
        (0xf8f1eb, INK)
    };
    let old = SelectObject(dc, GetStockObject(DC_BRUSH));
    let pen = SelectObject(dc, GetStockObject(NULL_PEN));
    SetDCBrushColor(dc, bg);
    let mut r = d.rcItem;
    RoundRect(dc, 0, 0, r.right + 1, r.bottom + 1, 10 * dpi / 96, 10 * dpi / 96);
    SelectObject(dc, old);
    SelectObject(dc, pen);
    let font = SelectObject(dc, SendMessageW(d.hwndItem, WM_GETFONT, 0, 0) as _);
    SetBkMode(dc, TRANSPARENT as _);
    SetTextColor(dc, fg);
    let label = read(d.hwndItem);
    let flags = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
    DrawTextW(dc, wide(&label).as_mut_ptr(), -1, &mut r, flags | DT_CENTER);
    SelectObject(dc, font);
    if d.itemState & ODS_FOCUS != 0 && d.itemState & ODS_NOFOCUSRECT == 0 {
        let mut focus = d.rcItem;
        InflateRect(&mut focus, -4, -4);
        DrawFocusRect(dc, &focus);
    }
}
unsafe extern "system" fn paint(h: HWND, m: u32, w: usize, l: isize, _: usize, _: usize) -> isize {
    let dpi = windows_sys::Win32::UI::HiDpi::GetDpiForWindow(h) as i32;
    match m {
        WM_GETMINMAXINFO => {
            let size = &mut (*(l as *mut MINMAXINFO)).ptMinTrackSize;
            size.x = 570 * dpi / 96;
            size.y = 514 * dpi / 96;
            return 0;
        }
        WM_ERASEBKGND => {
            let mut r = RECT::default();
            GetClientRect(h, &mut r);
            FillRect(w as _, &r, GetStockObject(WHITE_BRUSH));
            return 1;
        }
        WM_CTLCOLORSTATIC => {
            SetBkColor(w as _, WHITE);
            SetTextColor(w as _, if GetDlgCtrlID(l as _) == 420 { ACCENT } else { MUTED });
            return GetStockObject(WHITE_BRUSH) as _;
        }
        WM_DRAWITEM if l != 0 => {
            let d = &*(l as *const DRAWITEMSTRUCT);
            if d.CtlType == ODT_BUTTON {
                button_face(d, dpi);
                return 1;
            }
        }
        _ => (),
    }
    DefSubclassProc(h, m, w, l)
}
