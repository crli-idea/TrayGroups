use super::{proc, PREVIEW, REQUEST};
use crate::ui::Dialog;
use crate::{
    config::{Mode, Settings},
    controls,
    service::Session,
    Result,
};
use native_dialog::wide;
use std::path::Path;
use windows_sys::Win32::{
    System::Threading::GetCurrentThreadId,
    UI::{Controls::*, WindowsAndMessaging::*},
};

pub(super) struct View {
    pub(super) dialog: Dialog,
    session: Session,
    draft: Settings,
    index: usize,
}
impl Drop for View {
    fn drop(&mut self) {
        let _ = controls::preview(self.dialog.hwnd, None);
    }
}

impl View {
    pub(super) fn load(slot: &mut Option<Self>, home: &Path) -> Result<()> {
        let session = Session::load(home)?;
        let draft = session.config.settings.clone();
        let view = match slot {
            Some(v) => {
                v.session = session;
                v.draft = draft;
                v
            }
            None => slot.insert(Self {
                dialog: unsafe { Dialog::new(101, Some(proc))? },
                session,
                index: 0,
                draft,
            }),
        };
        view.populate(0);
        view.dialog.show();
        Ok(())
    }

    fn populate(&mut self, index: usize) {
        let view = &*self;
        let items = view.session.screens.iter().enumerate().map(|(i, m)| {
            let r = m.rect;
            let primary = if !m.online {
                "  离线"
            } else if r.left == 0 && r.top == 0 {
                "  主屏"
            } else {
                ""
            };
            format!(
                "{}  {}   {}{}",
                i + 1,
                view.draft
                    .monitors
                    .get(&m.device.key)
                    .map(|v| v.name.as_str())
                    .filter(|s| !s.is_empty())
                    .unwrap_or(&m.device.name),
                format_args!("{} × {}", r.right - r.left, r.bottom - r.top),
                primary
            )
        });
        view.combo(10, items, index);
        view.combo(
            17,
            ["保持系统布局", "居中", "平铺", "拉伸", "适应", "填充"].into_iter(),
            view.draft.defaults.wallpaper_mode as usize,
        );
        unsafe {
            CheckDlgButton(self.dialog.hwnd, 26, u32::from(self.draft.defaults.apply_on_startup));
        }
        self.index = index;
        if let Err(e) = self.show_screen() {
            self.dialog.set(23, e);
        }
    }

    fn combo(&self, id: i32, items: impl Iterator<Item = impl AsRef<str>>, selected: usize) {
        unsafe {
            let combo = GetDlgItem(self.dialog.hwnd, id);
            SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            for item in items {
                SendMessageW(combo, CB_ADDSTRING, 0, wide(item.as_ref()).as_ptr() as isize);
            }
            SendMessageW(combo, CB_SETCURSEL, selected, 0);
        }
    }
    fn selected(&self, id: i32) -> usize {
        unsafe { SendDlgItemMessageW(self.dialog.hwnd, id, CB_GETCURSEL, 0, 0) as usize }
    }

    fn collect(&mut self) {
        let m = &self.session.screens[self.index];
        let name = self.dialog.text(25);
        let name = name.trim();
        let rotation = self.selected(19).checked_sub(1).map(|n| n as u32 * 90);
        if self.draft.rotation(m) != rotation
            || name != m.device.name
            || self.draft.monitors.contains_key(&m.device.key)
        {
            let profile = self.draft.edit(m);
            profile.name = if name.is_empty() {
                m.device.name.clone()
            } else {
                name.into()
            };
            profile.rotation = rotation;
        }
        self.draft.defaults.wallpaper_mode = Mode::ALL.get(self.selected(17)).copied().unwrap_or_default();
        self.draft.defaults.apply_on_startup = unsafe { IsDlgButtonChecked(self.dialog.hwnd, 26) == BST_CHECKED };
    }
    fn show_screen(&self) -> Result<()> {
        let m = &self.session.screens[self.index];
        let name = self
            .draft
            .monitors
            .get(&m.device.key)
            .map(|v| v.name.as_str())
            .filter(|s| !s.is_empty())
            .unwrap_or(&m.device.name);
        self.dialog.set(25, name);
        let angle = self.draft.rotation(m).map_or(0, |n| n as usize / 90 + 1);
        self.combo(
            19,
            ["保持现状", "0°  默认", "90°  逆时针", "180°  翻转", "270°  顺时针"].into_iter(),
            angle,
        );
        let key = if m.device.key.starts_with("path:") {
            "按设备路径"
        } else {
            &m.device.key
        };
        let current = if !m.online {
            "离线".into()
        } else {
            m.device.degrees.map_or("未知".into(), |v| format!("当前 {v}°"))
        };
        self.dialog.set(24, &format!("{current} · {key}"));
        self.preview()
    }

    fn picture(&mut self, button: usize) -> Result<()> {
        let h = self.dialog.hwnd;
        let m = &self.session.screens[self.index];
        let path = match button {
            13 => {
                let file = controls::browse(h);
                // A modal picker may consume a wake message posted just before it opened.
                unsafe {
                    PostThreadMessageW(GetCurrentThreadId(), REQUEST, 0, 0);
                }
                file?
            }
            14 => {
                if let Some(p) = self.draft.monitors.get_mut(&m.device.key) {
                    p.wallpaper = None;
                }
                None
            }
            15 if m.image.is_empty() => return Err("当前屏幕没有可用的壁纸。"),
            15 => Some(m.image.clone()),
            _ => None,
        };
        if let Some(file) = path {
            self.draft.edit(m).wallpaper = Some(file);
        }
        self.preview()
    }
    fn preview(&self) -> Result<()> {
        let m = &self.session.screens[self.index];
        let h = self.dialog.hwnd;
        let selected = self.draft.selected(m);
        let label = if selected.is_some() {
            "此屏专用"
        } else {
            "未指定 · 当前壁纸"
        };
        self.dialog.set(21, label);
        let path = selected.unwrap_or(&m.image);
        self.dialog.set(22, path);
        self.dialog.set(
            23,
            if !m.online {
                "离线屏可保存，连接后再应用。"
            } else if selected.is_some() {
                "切换显示器可继续选图。"
            } else {
                "此屏将保留当前壁纸。"
            },
        );
        controls::preview(h, None)?;
        if !path.is_empty() {
            // Let the form appear before decoding a large photograph. Coalesce rapid selections.
            unsafe {
                let mut pending = MSG::default();
                while PeekMessageW(&mut pending, h, PREVIEW, PREVIEW, PM_REMOVE) != 0 {}
                if PostMessageW(h, PREVIEW, 0, 0) == 0 {
                    return Err("无法加载预览。");
                }
            }
        }
        Ok(())
    }

    pub(super) fn save(&mut self, apply: bool) -> Result<()> {
        self.collect();
        let key = self.session.screens[self.index].device.key.clone();
        let result = self.session.save(&self.draft, apply);
        if result.is_ok() {
            self.draft = self.session.config.settings.clone();
            let index = self
                .session
                .screens
                .iter()
                .position(|m| m.device.key == key)
                .unwrap_or(0);
            self.populate(index);
        }
        result?;
        self.dialog.set(
            23,
            if apply {
                "已保存并应用。"
            } else {
                "已保存，桌面未更改。"
            },
        );
        Ok(())
    }
    pub(super) fn dirty(&mut self) -> bool {
        self.collect();
        self.draft != self.session.config.settings
    }
    pub(super) fn load_preview(&self) -> Result<()> {
        let screen = &self.session.screens[self.index];
        let path = self.draft.selected(screen).unwrap_or(&screen.image);
        unsafe {
            windows_sys::Win32::Graphics::Gdi::UpdateWindow(self.dialog.hwnd);
        }
        controls::preview(self.dialog.hwnd, Some(&self.session.config.resolve(path)?))
    }
    pub(super) fn update(&mut self, id: usize) -> Result<()> {
        if id != 10 {
            return self.picture(id);
        }
        let index = self.selected(10);
        if index >= self.session.screens.len() || index == self.index {
            return Ok(());
        }
        self.collect();
        self.index = index;
        self.show_screen()
    }
}
