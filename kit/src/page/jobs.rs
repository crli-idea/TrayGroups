use super::*;
impl Page {
    pub(super) fn upgrades(&self) -> Vec<String> {
        self.rows
            .iter()
            .filter(|r| r["upgrade_available"] == true && r["id"] != "manager" && r["id"] != "update")
            .filter_map(|r| r["id"].as_str().map(str::to_owned))
            .collect()
    }
    pub(super) fn refresh(&mut self, w: &Window, host: &Host) -> Result<()> {
        let snapshot = host.call("update", "update.list", json!({}))?;
        let rows = snapshot["items"].as_array().ok_or("更新服务未返回组件列表")?;
        let changed = rows != &self.rows;
        let was_busy = self.busy;
        self.busy = snapshot["busy"] == true;
        if changed {
            let list = w.get(400);
            let old = self.current.clone();
            self.rows = rows.clone();
            unsafe {
                let top = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
                SendMessageW(list, WM_SETREDRAW, 0, 0);
                SendMessageW(list, LB_RESETCONTENT, 0, 0);
                for r in rows {
                    let label = format!(
                        "  {}      {}   →   {}      {}  {}",
                        r["id"].as_str().unwrap_or_default(),
                        r["current"].as_str().unwrap_or("未安装"),
                        r["latest"].as_str().unwrap_or("未检查"),
                        if r["auto_update"] == true { "自动" } else { "" },
                        r["message"].as_str().unwrap_or_default()
                    );
                    SendMessageW(list, LB_ADDSTRING, 0, wide(&label).as_ptr() as isize);
                }
                let sel = rows.iter().position(|r| r["id"] == old).unwrap_or(0);
                SendMessageW(list, LB_SETCURSEL, sel, 0);
                SendMessageW(list, LB_SETTOPINDEX, top as usize, 0);
                SendMessageW(list, WM_SETREDRAW, 1, 0);
                if self.tab != 0 {
                    show(w, 400, false);
                }
                windows_sys::Win32::Graphics::Gdi::InvalidateRect(list, std::ptr::null(), 1);
                if rows.get(sel).is_none_or(|r| r["id"] != old) {
                    self.select(w);
                }
            }
        }
        if self.busy || was_busy {
            unsafe {
                SendMessageW(
                    w.get(421),
                    PBM_SETPOS,
                    snapshot["progress"].as_u64().unwrap_or(0) as usize,
                    0,
                );
            }
        }
        let msg = snapshot["message"].as_str().unwrap_or_default();
        if self.message != msg || was_busy != self.busy {
            self.message = msg.into();
            if self.tab == 0 {
                text(w.get(420), msg);
            }
        }
        if changed || was_busy != self.busy {
            self.render(w);
        }
        Ok(())
    }
    fn tab(&mut self, w: &Window, host: &Host, id: u16) -> Result<()> {
        let hint = match id {
            424 => {
                (self.cfg, self.rev) = host.config("update")?;
                self.select(w);
                "来源填本地绝对目录或 github:组织/仓库。检查间隔对所有组件生效。"
            }
            406 => {
                let log = host.call("update", "update.history", json!({}))?;
                text(w.get(422), log.as_str().filter(|s| !s.is_empty()).unwrap_or("暂无记录"));
                ""
            }
            _ => "",
        };
        self.tab = if id == 425 { 0 } else { id };
        text(w.get(420), hint);
        self.render(w);
        Ok(())
    }
    fn submit(&mut self, w: &Window, host: &Host, id: u16) -> Result<()> {
        let op = match id {
            401 => "check",
            402 => "install",
            403 | 423 => "apply",
            404 => "remove",
            _ => "rollback",
        };
        let ids = if id == 423 {
            self.upgrades()
        } else {
            vec![self.current.clone()]
        };
        if ids.is_empty() {
            return Err("没有可更新的插件".into());
        }
        if matches!(id, 401..=403) {
            (self.cfg, self.rev) = host.config("update")?;
            let cfg = self.policy();
            if cfg["source"].as_str().unwrap_or("").is_empty()
                || ["sha256", "public_key"]
                    .iter()
                    .all(|k| cfg[k].as_str().unwrap_or("").is_empty())
            {
                self.tab(w, host, 424)?;
                text(
                    w.get(420),
                    "请先填写来源和校验信息（公钥或清单 SHA256），保存后再操作。",
                );
                return Ok(());
            }
        }
        if id != 401 && !confirm(w.hwnd, &format!("{}：{}？", read(w.get(id)), ids.join(", "))) {
            return Ok(());
        }
        let v = host.call(
            "update",
            &format!("update.{op}"),
            json!({"plugins":ids,"confirmed":true}),
        )?;
        if v["queued"] != true {
            return Err("任务未加入队列".into());
        }
        self.busy = true;
        self.message.clear();
        text(w.get(420), "已加入队列");
        self.render(w);
        self.refresh(w, host)
    }
    pub fn event(&mut self, w: &Window, host: &Host, id: u16, code: isize) -> Result<()> {
        match id {
            TIMER if code == 42 => self.refresh(w, host)?,
            400 if code == LBN_SELCHANGE as isize => {
                self.select(w);
                text(w.get(420), "");
                self.render(w);
            }
            407 if code == 0 => {
                self.save(w, host)?;
                self.tab = 0;
                self.render(w);
                self.refresh(w, host)?;
                text(w.get(420), "已保存设置");
            }
            406 | 424 | 425 if code == 0 => self.tab(w, host, id)?,
            401..=405 | 423 if code == 0 && !self.busy => self.submit(w, host, id)?,
            _ => (),
        }
        Ok(())
    }
}
