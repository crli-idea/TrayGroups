use super::*;
#[test]
fn create_dialog() {
    unsafe {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        let editor = Editor::new().unwrap();
        assert!(!editor.edit.is_null() && !editor.list.is_null());
        let mut bounds = RECT::default();
        let h = editor.dialog.hwnd;
        GetWindowRect(h, &mut bounds);
        let dpi = GetDpiForWindow(h) as i32;
        ShowWindow(h, SW_SHOWNOACTIVATE);
        let mut current = RECT::default();
        for target in [144, 192, 96] {
            assert!(IsWindow(h) != 0);
            let mut suggested = RECT {
                left: 0,
                top: 0,
                right: (bounds.right - bounds.left) * target / dpi,
                bottom: (bounds.bottom - bounds.top) * target / dpi,
            };
            SendMessageW(
                h,
                WM_DPICHANGED,
                (target as usize) * 0x10001,
                &mut suggested as *mut _ as isize,
            );
            let rect = |id| {
                let mut r = RECT::default();
                assert_ne!(
                    GetWindowRect(GetDlgItem(h, id), &mut r),
                    0,
                    "id {id}, valid {}, err {}",
                    IsWindow(h),
                    GetLastError()
                );
                r
            };
            assert_ne!(GetWindowRect(h, &mut current), 0);
            let (list, combo, save, clear, close) = (rect(1), rect(10), rect(11), rect(12), rect(2));
            println!(
                "dpi={target} width={} list={} input={} save={}",
                current.right - current.left,
                list.right - list.left,
                combo.right - combo.left,
                save.right - save.left
            );
            assert!(
                list.right > list.left
                    && combo.right > combo.left
                    && save.right > save.left
                    && combo.bottom <= rect(16).top
                    && rect(16).bottom <= list.top
                    && list.bottom <= close.top
                    && rect(3).right <= rect(13).left
                    && combo.right <= save.left
                    && save.right <= clear.left
                    && clear.right <= current.right
                    && close.bottom <= current.bottom
            );
        }
    }
}

#[test]
fn editable_selection() {
    use crate::{
        identity::{Identity, Match},
        shell::{Icon, Image},
    };
    unsafe {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        let mut editor = Editor::new().unwrap();
        let mut state = Session::load(std::env::current_exe().unwrap().join("fixture")).unwrap();
        state.paused = false;
        let mut rows = vec![];
        for (i, (name, group, stock)) in [
            ("安全中心", None, IDI_SHIELD),
            ("音量控制", Some("常用"), IDI_APPLICATION),
            ("消息通知", Some("常用"), IDI_INFORMATION),
            ("桌面便签", Some("效率工具"), IDI_APPLICATION),
            ("文件同步", None, IDI_APPLICATION),
            ("网络状态", None, IDI_INFORMATION),
            ("音乐播放器", Some("影音"), IDI_APPLICATION),
            ("电源管理", None, IDI_WARNING),
            ("截图工具", Some("效率工具"), IDI_APPLICATION),
            ("系统更新", None, IDI_INFORMATION),
            ("输入法", None, IDI_APPLICATION),
            ("蓝牙设备", None, IDI_APPLICATION),
        ]
        .into_iter()
        .enumerate()
        {
            let identity = Identity {
                id: i as u32,
                path: format!("{name}.exe"),
                ..Default::default()
            };
            if group.is_some() {
                state.owned.push(identity.clone());
            }
            rows.push(Row {
                icon: Icon {
                    identity,
                    hidden: i == 0 || group.is_some(),
                    verified: true,
                    version: 4,
                    image: Image(CopyIcon(LoadIconW(null_mut(), stock))),
                    label: if i == 1 {
                        "扬声器\r\n音量 32%".into()
                    } else {
                        [
                            "受保护",
                            "",
                            "3 条未读",
                            "待办事项",
                            "同步完成",
                            "已连接",
                            "播放中",
                            "正在充电",
                            "快捷键 F1",
                            "已是最新版本",
                            "中文",
                            "已连接",
                        ][i]
                            .into()
                    },
                    overflow: false,
                },
                rule: Match {
                    group: group.map(String::from),
                    key: Some(name.into()),
                    conflict: false,
                },
            });
        }
        editor.populate(&state, rows);
        assert_eq!(selected(editor.list), 1);
        assert_eq!(GetWindowTextLengthW(editor.edit), 2);
        let mut caption = [0u16; 128];
        let n = GetDlgItemTextW(editor.dialog.hwnd, 3, caption.as_mut_ptr(), 128);
        assert!(String::from_utf16_lossy(&caption[..n as usize]).ends_with("扬声器 · 音量 32%"));
        assert_ne!(
            windows_sys::Win32::UI::Input::KeyboardAndMouse::IsWindowEnabled(GetDlgItem(editor.dialog.hwnd, 12)),
            0
        );
        if std::env::var_os("TRAY_EDITOR_PREVIEW").is_some() {
            ShowWindow(editor.dialog.hwnd, SW_SHOW);
            SetFocus(editor.list);
            for _ in 0..120 {
                let mut msg = MSG::default();
                while PeekMessageW(&mut msg, null_mut(), 0, 0, PM_REMOVE) != 0 {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                std::thread::sleep(std::time::Duration::from_millis(25));
            }
        }
        let change = LVITEMW {
            state: LVIS_SELECTED,
            stateMask: LVIS_SELECTED,
            ..Default::default()
        };
        SendMessageW(editor.list, LVM_SETITEMSTATE, 4, &change as *const _ as isize);
        assert_eq!(selected(editor.list), 4);
        assert_eq!(GetWindowTextLengthW(editor.edit), 0);
        assert_eq!(
            windows_sys::Win32::UI::Input::KeyboardAndMouse::IsWindowEnabled(GetDlgItem(editor.dialog.hwnd, 12)),
            0
        );
    }
}
