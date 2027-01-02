use crate::ui::Dialog;
use crate::{
    now, schedule,
    service::{Action, Capture},
    settings::Settings,
    Result,
};
use std::time::Duration;
use windows_sys::Win32::{
    Foundation::*,
    UI::{Controls::*, WindowsAndMessaging::*},
};

pub const WAKE: u32 = WM_APP + 1;
const BUTTON: u32 = WM_APP + 2;
const PREVIEW: u32 = WM_APP + 3;

unsafe extern "system" fn proc(h: HWND, m: u32, w: usize, l: isize) -> isize {
    match m {
        WM_COMMAND if matches!(w, 1 | 14 | 15) => {
            PostMessageW(h, BUTTON, w, 0);
        }
        WM_COMMAND if w >> 16 == EN_CHANGE as usize && w as u16 == 13 => {
            PostMessageW(h, PREVIEW, 0, 0);
        }
        _ => return crate::ui::standard(h, m, w, l),
    }
    1
}

pub struct View {
    form: Dialog,
}
impl View {
    pub fn new() -> Result<Self> {
        Ok(Self {
            form: unsafe { Dialog::new(101, Some(proc))? },
        })
    }
    pub fn visible(&self) -> bool {
        self.form.visible()
    }
    pub fn close(&self) {
        self.form.hide();
    }
    pub fn show(&self, service: &Capture) {
        if !self.visible() {
            self.fields(service.settings());
            self.status(service);
        }
        self.form.show();
    }
    fn fields(&self, s: &Settings) {
        unsafe {
            CheckDlgButton(self.form.hwnd, 10, u32::from(s.enabled));
        }
        self.form.set(11, &s.interval_minutes.to_string());
        self.form.set(12, &s.output_directory);
        self.form.set(13, &s.file_name_format);
        self.preview();
    }
    fn preview(&self) {
        let t = now();
        let example = match schedule::format(&self.form.text(13), &t) {
            Ok(name) => format!("示例    {:04}-{:02}-{:02}\\{name}.png", t.wYear, t.wMonth, t.wDay),
            Err(e) => e.into(),
        };
        self.form.set(21, &example);
    }
    fn draft(&self) -> Settings {
        Settings {
            enabled: unsafe { IsDlgButtonChecked(self.form.hwnd, 10) } == BST_CHECKED,
            interval_minutes: self.form.text(11).parse().unwrap_or(0),
            output_directory: self.form.text(12).trim().into(),
            file_name_format: self.form.text(13),
        }
    }

    pub fn status(&self, service: &Capture) {
        let next = match service.next() {
            Some(slot) => format!("下次  {:02}:{:02}", slot % 1440 / 60, slot % 60),
            None => "已暂停".into(),
        };
        self.form.set(20, &next);
        self.form.set(22, &service.last);
    }
    pub fn apply(&self, service: &mut Capture, action: Action) -> Result<()> {
        let config = matches!(action, Action::Enable(_) | Action::Reload | Action::Save(_));
        let reloading = matches!(action, Action::Reload);
        let result = if matches!(action, Action::Enable(_) | Action::Reload) && self.draft() != *service.settings() {
            Err("请先保存或关闭设置窗口。")
        } else {
            service.execute(action)
        };
        match result {
            Err(e) => self.form.set(22, e),
            Ok(()) if config => {
                self.fields(service.settings());
                self.status(service);
                self.form.set(
                    22,
                    if reloading {
                        "已重新读取配置。"
                    } else {
                        "设置已保存。"
                    },
                );
            }
            Ok(()) => self.status(service),
        }
        result
    }
    pub fn pump(&self, service: &mut Capture, wait: Duration) -> Result<()> {
        let h = self.form.hwnd;
        let Some(msg) = crate::ui::next_message(wait)? else {
            return Ok(());
        };
        match msg.message {
            crate::ui::DISMISS if msg.hwnd == h => self.form.hide(),
            BUTTON if msg.hwnd == h && self.visible() => {
                let action = match msg.wParam {
                    1 => Action::Save(self.draft()),
                    14 => Action::Now,
                    15 => Action::Open,
                    _ => return Ok(()),
                };
                if msg.wParam != 1 && self.draft() != *service.settings() {
                    self.form.set(22, "请先保存已修改的设置。");
                } else {
                    let _ = self.apply(service, action);
                }
            }
            PREVIEW if msg.hwnd == h && self.visible() => self.preview(),
            _ => unsafe {
                if !self.visible() || !crate::ui::input(h, &msg) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            },
        }
        Ok(())
    }
}
