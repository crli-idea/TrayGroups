use crate::shell;
use std::{collections::BTreeMap, ptr::null_mut};
use windows_sys::Win32::{
    Graphics::Gdi::*,
    System::Com::*,
    UI::{Controls::*, HiDpi::*, WindowsAndMessaging::*},
};

// Read-only measurement of the actual notification images. No names, paths or pixels are saved.
#[test]
#[ignore = "Windows 10 with interactive Explorer"]
fn icon_visibility() {
    unsafe {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        assert!(CoInitializeEx(null_mut(), COINIT_APARTMENTTHREADED as u32) >= 0);
        let mut icons = shell::scan(&[]).unwrap();
        assert!(!icons.is_empty());
        let mut hints = BTreeMap::new();
        for icon in &icons {
            let program = icon.identity.path.rsplit('\\').next().unwrap();
            assert!(!icon.hint().is_empty());
            let kind = if icon.label.trim().is_empty() {
                "empty"
            } else if program.eq_ignore_ascii_case(icon.label.trim()) {
                "filename"
            } else if icon.label.lines().count() > 1 {
                "multiline"
            } else {
                "text"
            };
            *hints.entry((icon.hidden, kind)).or_insert(0) += 1;
        }
        println!("Tray hints (hidden, kind): {hints:?}");
        let mut counts = BTreeMap::new();
        let dc = CreateCompatibleDC(null_mut());
        let info = BITMAPINFO {
            bmiHeader: BITMAPINFOHEADER {
                biSize: std::mem::size_of::<BITMAPINFOHEADER>() as u32,
                biWidth: 56,
                biHeight: -56,
                biPlanes: 1,
                biBitCount: 32,
                ..Default::default()
            },
            ..Default::default()
        };
        let mut pixels = null_mut();
        let bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &mut pixels, null_mut(), 0);
        assert!(!bmp.is_null());
        let prev = SelectObject(dc, bmp);
        println!("Explorer: {:?}", shell::grid_metrics());
        for (list, black) in [(true, false), (false, true), (false, false)] {
            for target in [16, 24, 32] {
                let images = ImageList_Create(target, target, ILC_COLOR32 | ILC_MASK, 1, 1);
                for ic in &mut icons {
                    let original = shell::Image(CopyIcon(ic.image.0));
                    ic.prepare(target, black);
                    let mut image = ic.image.0;
                    let size = target;
                    if list {
                        let n = ImageList_ReplaceIcon(images, -1, image);
                        assert!(n >= 0);
                        image = ImageList_GetIcon(images, n, ILD_TRANSPARENT);
                    }
                    let coverage = |bg| {
                        PatBlt(dc, 0, 0, 56, 56, if bg == 0 { BLACKNESS } else { WHITENESS });
                        if image.is_null() || DrawIconEx(dc, 0, 0, image, size, size, 0, null_mut(), DI_NORMAL) == 0 {
                            return 0;
                        }
                        GdiFlush();
                        std::slice::from_raw_parts(pixels.cast::<u8>(), 56 * 56 * 4)
                            .as_chunks::<4>()
                            .0
                            .iter()
                            .filter(|p| p[..3].iter().any(|v| v.abs_diff(bg) > 64))
                            .count()
                    };
                    let (light, dark) = (coverage(255), coverage(0));
                    let state = if light.max(dark) < 10 {
                        "empty"
                    } else if black && dark * 4 < light {
                        "dark"
                    } else if !black && light * 4 < dark {
                        "pale"
                    } else {
                        "visible"
                    };
                    *counts.entry((list, black, target, state)).or_insert(0) += 1;
                    if list {
                        DestroyIcon(image);
                    }
                    ic.image = original;
                }
                ImageList_Destroy(images);
            }
        }
        println!("dpi={} (list, dark, pixels, visibility): {counts:?}", GetDpiForSystem());
        assert!(counts.keys().all(|(_, _, _, s)| *s == "visible"));
        SelectObject(dc, prev);
        DeleteObject(bmp);
        DeleteDC(dc);
        CoUninitialize();
    }
}
