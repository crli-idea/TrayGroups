use crate::ui::{wide, Dialog};
use crate::{config::Settings, mapping::Target, service::Watch, Result};
use std::time::Duration;
use windows_sys::Win32::{
    Foundation::*,
    UI::{Controls::*, WindowsAndMessaging::*},
};

pub const WAKE: u32 = WM_APP + 1;
const BUTTON: u32 = WM_APP + 2;
unsafe extern "system" fn proc(h: HWND, m: u32, w: usize, l: isize) -> isize {
    match m {
        WM_COMMAND if matches!(w, 1 | 14 | 15) => {
            PostMessageW(h, BUTTON, w, 0);
        }
        WM_COMMAND if w as u16 == 20 && w >> 16 == LBN_SELCHANGE as usize => {
            PostMessageW(h, BUTTON, 20, 0);
        }
        _ => return crate::ui::standard(h, m, w, l),
    }
    1
}

pub struct View {
    form: Dialog,
    rows: Vec<(Target, String)>,
}
impl View {
    pub fn new() -> Result<Self> {
        Ok(Self {
            rows: vec![],
            form: unsafe { Dialog::new(101, Some(proc))? },
        })
    }
    pub fn visible(&self) -> bool {
        self.form.visible()
    }
    pub fn close(&self) {
        self.form.hide();
    }
    pub fn show(&mut self, service: &Watch) {
        if !self.visible() {
            let cfg = service.config.settings;
            unsafe {
                CheckDlgButton(self.form.hwnd, 10, cfg.auto_repair.into());
            }
            self.form.set(11, &cfg.interval_seconds.to_string());
            self.form.set(12, &cfg.failure_threshold.to_string());
            self.form.set(22, "只恢复原映射，不强制断开使用中的网络盘。");
            self.status(service);
        }
        self.form.show()
    }
    fn selected(&self) -> Option<&Target> {
        let i = unsafe { SendDlgItemMessageW(self.form.hwnd, 20, LB_GETCURSEL, 0, 0) };
        self.rows.get(i as usize).map(|r| &r.0)
    }
    fn detail(&self) {
        self.form.set(
            21,
            self.selected()
                .map_or("未发现保存的 SSHFS-Win 密钥映射。", |t| &t.remote),
        );
    }
    pub fn status(&mut self, service: &Watch) {
        let rows: Vec<_> = service
            .drives
            .values()
            .map(|d| {
                let error = if d.code == 0 {
                    String::new()
                } else {
                    format!("    失败 {} 次    Win32 {}", d.misses, d.code)
                };
                let label = format!("{}    {}{}    {}", d.target.drive, d.state, error, d.target.remote);
                (d.target.clone(), label)
            })
            .collect();
        if self.rows != rows {
            let selected = self
                .selected()
                .and_then(|t| rows.iter().position(|r| r.0.drive == t.drive))
                .unwrap_or_default();
            unsafe {
                let list = GetDlgItem(self.form.hwnd, 20);
                SendMessageW(list, LB_RESETCONTENT, 0, 0);
                for (_, label) in &rows {
                    SendMessageW(list, LB_ADDSTRING, 0, wide(label).as_ptr() as isize);
                }
                SendMessageW(list, LB_SETCURSEL, selected, 0);
            }
            self.rows = rows;
        }
        self.detail();
    }
    fn apply(&mut self, service: &mut Watch, id: usize) {
        let result = match id {
            1 => service
                .save(Settings {
                    auto_repair: unsafe { IsDlgButtonChecked(self.form.hwnd, 10) == BST_CHECKED },
                    interval_seconds: self.form.text(11).parse().unwrap_or_default(),
                    failure_threshold: self.form.text(12).parse().unwrap_or_default(),
                })
                .map(|_| "设置已保存。"),
            14 => {
                service.scan();
                Ok("已请求重新检测。")
            }
            15 => self
                .selected()
                .ok_or("请先选择网络盘。")
                .and_then(|t| service.retry(t))
                .map(|_| "已请求重连，稍后复查。"),
            _ => {
                self.detail();
                return;
            }
        };
        self.status(service);
        self.form.set(22, result.unwrap_or_else(|e| e));
    }
    pub fn pump(&mut self, service: &mut Watch, wait: Duration) -> Result<()> {
        let h = self.form.hwnd;
        let Some(msg) = crate::ui::next_message(wait)? else {
            return Ok(());
        };
        match msg.message {
            crate::ui::DISMISS if msg.hwnd == h => self.form.hide(),
            BUTTON if msg.hwnd == h && self.visible() => {
                self.apply(service, msg.wParam);
            }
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
