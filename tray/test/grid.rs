use super::*;
use crate::identity::Match;
use crate::shell::{Icon, Image};

fn rows(count: u32) -> Vec<Row> {
    (0..count)
        .map(|id| Row {
            icon: Icon {
                identity: Identity {
                    id,
                    ..Default::default()
                },
                hidden: true,
                verified: true,
                version: 4,
                image: Image(null_mut()),
                label: format!("Icon {id}"),
                overflow: true,
            },
            rule: Match {
                group: Some("常用".into()),
                ..Default::default()
            },
        })
        .collect()
}

#[test]
fn grid_selection_and_native_tips() {
    unsafe {
        InitCommonControls();
        let h = CreateWindowExW(
            0,
            w!("STATIC"),
            null(),
            WS_POPUP,
            0,
            0,
            240,
            240,
            null_mut(),
            null_mut(),
            null_mut(),
            null(),
        );
        assert!(!h.is_null());
        let mut p = Panel {
            rows: rows(15),
            cell: 60,
            icon: 24,
            cols: 4,
            lines: 4,
            ..Default::default()
        };
        p.bind_tips(h);
        let tips = p.tips;
        assert_eq!(SendMessageW(tips, TTM_GETTOOLCOUNT, 0, 0), 15);
        PANEL.set(p);
        for i in 0..16 {
            let x = i % 4 * 60 + 30;
            let y = i / 4 * 60 + 30;
            let selected = hit(x | (y << 16));
            if i == 15 {
                assert!(selected.is_none());
                continue;
            }
            assert_eq!(selected.unwrap().id, i as u32);
            let mut buf = [0u16; 256];
            let tool = TTTOOLINFOW {
                cbSize: std::mem::offset_of!(TTTOOLINFOW, lpReserved) as u32,
                hwnd: h,
                uId: i as usize + 1,
                lpszText: buf.as_mut_ptr(),
                ..Default::default()
            };
            SendMessageW(tips, TTM_GETTEXTW, buf.len(), &tool as *const _ as isize);
            let n = buf.iter().position(|n| *n == 0).unwrap();
            assert_eq!(String::from_utf16_lossy(&buf[..n]), format!("Icon {i}\n常用"));
        }
        assert!(hit(-1).is_none());
        assert!(hit(240).is_none());
        close(h);
        assert_eq!(IsWindow(tips), 0);
        assert!(hit(0).is_none());
        DestroyWindow(h);
    }
}
