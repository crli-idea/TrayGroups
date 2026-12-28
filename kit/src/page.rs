//! Update view shared by the two windows. No download or package code lives here.
use super::{json, ui::windows::*, Host, Result, Value};
use windows_sys::Win32::{
    Foundation::*,
    UI::{Controls::*, WindowsAndMessaging::*},
};
pub const BEGIN: u16 = 400;
const END: u16 = 424;
pub struct Page {
    ids: Vec<String>,
    cfg: Value,
    rev: u64,
    current: String,
    log: bool,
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
            WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY as u32 | LBS_NOINTEGRALHEIGHT as u32,
        );
        for (i, label) in ["检查更新", "安装", "更新", "卸载", "回滚", "历史记录", "保存设置"]
            .iter()
            .enumerate()
        {
            w.button(401 + i as u16, label);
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
        w.button(423, "更新全部");
        let mut page = Self {
            ids: vec![],
            cfg,
            rev,
            current: String::new(),
            log: false,
        };
        page.refresh(w, host)?;
        page.select(w);
        unsafe {
            SetTimer(w.hwnd, 42, 1200, None);
        }
        Ok(page)
    }
    pub fn layout(&self, w: &Window, x: i32, y: i32, width: i32, height: i32) {
        w.place(419, x, y, width, 24);
        let list = (height - 305).max(75);
        w.place(400, x, y + 26, width, list);
        let y = y + list + 32;
        w.grid(&[401, 402, 403, 404, 405, 406], 6, [x, y, width, 28], 3);
        for i in 0..5 {
            let ny = y + 39 + i as i32 * 29;
            w.place(409 + i * 2, x, ny + 3, 120, 24);
            w.place(410 + i * 2, x + 120, ny, width - 120, 24);
        }
        w.place(408, x, y + 188, 110, 27);
        w.place(407, x + 120, y + 188, 98, 27);
        w.place(423, x + 224, y + 188, 100, 27);
        w.place(420, x, y + 220, width, 24);
        w.place(421, x, y + 245, width, 8);
        w.place(422, x, y + 26, width, list);
        show(w, 422, self.log);
        show(w, 400, !self.log);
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
        self.current = self.ids.get(index(w)).cloned().unwrap_or_default();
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
        let hours = read(w.get(416)).parse::<u64>().map_err(|_| "检查间隔应为 1–720 小时")?;
        if !(1..=720).contains(&hours) || self.current.is_empty() {
            return Err("检查选择项和间隔".into());
        }
        let mut draft = self.cfg.clone();
        draft["check_hours"] = json!(hours);
        let key = if self.current == "manager" {
            "manager"
        } else {
            "plugins"
        };
        let item = if key == "manager" {
            &mut draft[key]
        } else {
            &mut draft[key][&self.current]
        };
        for (id, k) in [(410, "source"), (412, "pin"), (414, "sha256"), (418, "public_key")] {
            item[k] = json!(read(w.get(id)).trim())
        }
        item["auto_update"] = json!(unsafe { SendMessageW(w.get(408), BM_GETCHECK, 0, 0) } == 1);
        let saved = host.patch(
            "update",
            self.rev,
            json!({"check_hours":hours,(key):draft[key]}),
            "commit",
        )?;
        self.cfg = draft;
        self.rev = saved["saved"].as_u64().ok_or("revision")?;
        text(w.get(420), "已保存");
        Ok(())
    }
    fn refresh(&mut self, w: &Window, host: &Host) -> Result<()> {
        let snapshot = host.call("update", "update.list", json!({}))?;
        let list = w.get(400);
        let items = snapshot["items"].as_array().ok_or("空列表")?;
        self.ids.clear();
        unsafe {
            SendMessageW(list, LB_RESETCONTENT, 0, 0);
        }
        for row in items {
            let id = row["id"].as_str().unwrap_or_default();
            let line = format!(
                "  {}    {}  →  {}    {}  {}",
                id,
                row["current"].as_str().unwrap_or("未安装"),
                row["latest"].as_str().unwrap_or("未检查"),
                if row["auto_update"] == true { "自动" } else { "" },
                row["message"].as_str().unwrap_or("")
            );
            unsafe {
                SendMessageW(list, LB_ADDSTRING, 0, wide(&line).as_ptr() as isize);
            }
            self.ids.push(id.into())
        }
        let sel = self.ids.iter().position(|v| v == &self.current).unwrap_or(0);
        unsafe {
            SendMessageW(list, LB_SETCURSEL, sel, 0);
            SendMessageW(
                w.get(421),
                PBM_SETPOS,
                snapshot["progress"].as_u64().unwrap_or(0) as usize,
                0,
            );
        }
        if !snapshot["message"].as_str().unwrap_or_default().is_empty() {
            text(w.get(420), snapshot["message"].as_str().unwrap_or("就绪"));
        }
        Ok(())
    }
    pub fn event(&mut self, w: &Window, host: &Host, id: u16, code: isize) -> Result<()> {
        match id {
            TIMER if code == 42 => self.refresh(w, host)?,
            400 if code == LBN_SELCHANGE as isize => self.select(w),
            407 if code == 0 => self.save(w, host)?,
            406 if code == 0 => {
                self.log = !self.log;
                if self.log {
                    let log = host.call("update", "update.history", json!({}))?;
                    text(w.get(422), log.as_str().unwrap_or(""));
                }
                text(w.get(406), if self.log { "返回列表" } else { "历史记录" });
                show(w, 422, self.log);
                show(w, 400, !self.log);
            }
            401..=405 | 423 if code == 0 => {
                let cmd = match id {
                    401 => "check",
                    402 => "install",
                    403 | 423 => "apply",
                    404 => "remove",
                    _ => "rollback",
                };
                let ids = if id == 423 || id == 401 {
                    self.ids.clone()
                } else {
                    vec![self.current.clone()]
                };
                if id != 401 && !confirm(w.hwnd, &format!("{}：{}？", read(w.get(id)), ids.join(", "))) {
                    return Ok(());
                }
                let res = host.call(
                    "update",
                    &format!("update.{cmd}"),
                    json!({"plugins":ids,"confirmed":true}),
                )?;
                text(
                    w.get(420),
                    if res["queued"] == true {
                        "已加入队列"
                    } else {
                        "请求未确认"
                    },
                );
            }
            _ => (),
        }
        Ok(())
    }
}
