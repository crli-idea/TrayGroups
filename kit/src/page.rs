//! Update view shared by the two windows. No download or package code lives here.
use super::{json, ui::windows::*, Host, Result, Value};
use windows_sys::Win32::{
    Foundation::*,
    UI::{Controls::*, WindowsAndMessaging::*},
};
pub const BEGIN: u16 = 400;
const END: u16 = 426;
pub struct Page {
    rows: Vec<Value>,
    busy: bool,
    message: String,
    rect: std::cell::Cell<[i32; 4]>,
    cfg: Value,
    rev: u64,
    current: String,
    tab: u16,
}
fn index(w: &Window) -> usize {
    unsafe { SendMessageW(w.get(400), LB_GETCURSEL, 0, 0) as usize }
}
pub fn show(w: &Window, id: u16, visible: bool) {
    unsafe {
        ShowWindow(w.get(id), if visible { SW_SHOW } else { SW_HIDE });
    }
}
pub fn position(w: &Window, host: &Host, name: &str, save: bool) {
    let dir = host.0.join("data").join(name);
    let file = dir.join("position.json");
    unsafe {
        if save {
            let mut r = RECT::default();
            if IsIconic(w.hwnd) == 0
                && IsZoomed(w.hwnd) == 0
                && GetWindowRect(w.hwnd, &mut r) != 0
                && std::fs::create_dir_all(dir).is_ok()
            {
                let _ = std::fs::write(
                    file,
                    json!([r.left, r.top, r.right - r.left, r.bottom - r.top]).to_string(),
                );
            }
        } else if let Some([x, y, b, h]) = std::fs::read(file)
            .ok()
            .and_then(|s| serde_json::from_slice::<[i32; 4]>(&s).ok())
        {
            use windows_sys::Win32::Graphics::Gdi::*;
            if b >= 500 && h >= 360 && !MonitorFromPoint(POINT { x, y }, MONITOR_DEFAULTTONULL).is_null() {
                SetWindowPos(w.hwnd, std::ptr::null_mut(), x, y, b, h, SWP_NOZORDER);
            }
        }
    }
}
impl Page {
    pub fn new(w: &Window, host: &Host) -> Result<Self> {
        let (cfg, rev) = host.config("update")?;
        w.add(
            400,
            "LISTBOX",
            "",
            WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY as u32 | LBS_NOINTEGRALHEIGHT as u32,
        );
        for (i, label) in ["检查更新", "安装", "更新", "卸载", "回滚", "历史记录", "保存设置"]
            .iter()
            .enumerate()
        {
            super::style::button(w, 401 + i as u16, label);
        }
        unsafe {
            SendMessageW(w.get(400), LB_SETITEMHEIGHT, 0, w.scale(30) as isize);
        }
        w.add(408, "BUTTON", "自动更新", WS_TABSTOP | BS_AUTOCHECKBOX as u32);
        for (i, s) in ["来源", "锁定版本", "清单 SHA256", "检查间隔 (小时)", "签名公钥"]
            .iter()
            .enumerate()
        {
            w.label(409 + 2 * i as u16, s);
            w.add(
                410 + 2 * i as u16,
                "EDIT",
                "",
                WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL as u32,
            );
        }
        w.label(419, "当前版本  →  可用版本");
        w.label(420, "");
        w.progress(421);
        w.add(
            422,
            "EDIT",
            "",
            WS_BORDER | WS_VSCROLL | (ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL) as u32,
        );
        super::style::button(w, 423, "更新全部");
        super::style::button(w, 424, "来源与设置");
        super::style::button(w, 425, "返回列表");
        let mut page = Self {
            rows: vec![],
            busy: false,
            message: String::new(),
            rect: Default::default(),
            cfg,
            rev,
            current: String::new(),
            tab: 0,
        };
        page.refresh(w, host)?;

        unsafe {
            SetTimer(w.hwnd, 42, 1200, None);
        }
        Ok(page)
    }
    pub fn layout(&self, w: &Window, x: i32, y: i32, width: i32, height: i32) {
        self.rect.set([x, y, width, height]);
        self.render(w);
    }
    fn render(&self, w: &Window) {
        let [x, y, width, height] = self.rect.get();
        if width == 0 {
            return;
        }
        let bottom = y + height;
        let top = y + 46;
        let list = self.tab == 0;
        let settings = self.tab == 424;
        let row = self.rows.iter().find(|r| r["id"] == self.current);
        let installed = row.is_some_and(|r| r["current"].is_string());
        let core = matches!(self.current.as_str(), "manager" | "update");
        let rollback = row.is_some_and(|r| r["backup"] == true);
        for id in BEGIN..END {
            show(
                w,
                id,
                match id {
                    400 | 401 | 406 | 424 => list,
                    402 => list && !installed,
                    403 => list && installed,
                    404 => list && installed && !core,
                    405 => list && rollback,
                    407..=418 => settings,
                    422 => self.tab == 406,
                    423 => list && !self.upgrades().is_empty(),
                    425 => !list,
                    421 => self.busy,
                    _ => true,
                },
            );
        }
        for id in [401, 402, 403, 404, 405, 407, 423] {
            enable(w.get(id), !self.busy);
        }
        let heading = match self.tab {
            424 => format!("{}   /   更新设置", self.current),
            406 => "最近 60 条记录".into(),
            _ => "组件     /     当前版本 → 可用版本".into(),
        };
        text(w.get(419), &heading);
        w.place(419, x, y + 5, width - if list { 220 } else { 110 }, 30);
        w.place(425, x + width - 100, y, 100, 32);
        w.place(406, x + width - 98, y, 98, 32);
        w.place(424, x + width - 218, y, 112, 32);
        w.place(400, x, top, width, height - 140);
        w.place(422, x, top, width, height - 96);
        let mut left = x;
        for id in [401, 402, 403, 404, 405, 423] {
            if unsafe { GetWindowLongW(w.get(id), GWL_STYLE) as u32 & WS_VISIBLE } != 0 {
                let len = if matches!(id, 401 | 423) { 94 } else { 74 };
                w.place(id, left, bottom - 84, len, 32);
                left += len + 8;
            }
        }
        for i in 0..5 {
            let ny = top + 39 * i as i32;
            w.place(409 + i * 2, x, ny + 4, 129, 26);
            w.place(410 + i * 2, x + 129, ny, width - 129, 28);
        }
        w.place(408, x, top + 200, 115, 32);
        w.place(407, x + 129, top + 200, 112, 32);
        w.place(420, x, bottom - 42, width, 40);
        w.place(421, x, bottom - 5, width, 5);
    }
    pub fn remove(self, w: &Window) {
        unsafe {
            KillTimer(w.hwnd, 42);
            for id in BEGIN..END {
                DestroyWindow(w.get(id));
            }
        }
    }
    fn policy(&self) -> &Value {
        if self.current == "manager" {
            &self.cfg["manager"]
        } else {
            &self.cfg["plugins"][&self.current]
        }
    }
    fn select(&mut self, w: &Window) {
        self.current = self
            .rows
            .get(index(w))
            .and_then(|v| v["id"].as_str())
            .unwrap_or_default()
            .to_owned();
        let cfg = self.policy();
        for (id, key) in [(410, "source"), (412, "pin"), (414, "sha256"), (418, "public_key")] {
            text(w.get(id), cfg[key].as_str().unwrap_or(""));
        }
        text(w.get(416), &self.cfg["check_hours"].as_u64().unwrap_or(24).to_string());
        let auto = cfg["auto_update"].as_bool().unwrap_or(false);
        unsafe {
            SendMessageW(w.get(408), BM_SETCHECK, auto as usize, 0);
        }
    }
    fn save(&mut self, w: &Window, host: &Host) -> Result<()> {
        let mut fields: Vec<_> = [410, 414, 418, 412, 416]
            .map(|id| read(w.get(id)).trim().to_string())
            .into();
        fields.push((unsafe { SendMessageW(w.get(408), BM_GETCHECK, 0, 0) } == 1).to_string());
        let patch = super::ops::update_patch(&self.cfg, &self.current, &fields)?;
        let saved = host.patch("update", self.rev, patch.clone(), "commit")?;
        for (k, v) in patch.as_object().unwrap() {
            self.cfg[k] = v.clone();
        }
        self.rev = saved["saved"].as_u64().ok_or("revision")?;
        text(w.get(420), "已保存");
        Ok(())
    }
}
mod jobs;
