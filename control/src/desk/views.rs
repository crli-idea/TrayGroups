use super::*;
use edit::Editor;
#[derive(Default)]
pub(super) struct Updates {
    snapshot: Value,
    current: String,
    history: Option<String>,
    confirm: Option<(&'static str, Vec<String>)>,
    timer: u8,
    pub(super) policy: Option<Editor>,
}
impl Updates {
    fn rows(&self) -> &[Value] {
        self.snapshot["items"].as_array().map(Vec::as_slice).unwrap_or_default()
    }
    pub fn checked(&self) -> bool {
        self.rows().iter().any(|i| i["latest"].is_string())
    }
    pub fn available(&self, id: &str) -> bool {
        self.rows()
            .iter()
            .any(|i| i["id"] == id && i["upgrade_available"] == true)
    }
    fn set(&mut self, data: Value) -> Result<()> {
        if !data["items"].is_array() {
            return Err("更新服务没有返回组件列表".into());
        }
        self.snapshot = data;
        if !self.rows().iter().any(|r| r["id"] == self.current) {
            self.policy = None;
            self.confirm = None;
            self.current = self
                .rows()
                .first()
                .and_then(|r| r["id"].as_str())
                .unwrap_or_default()
                .to_owned();
        }
        Ok(())
    }
}
impl Desk {
    pub(super) fn switch(&mut self, tab: Tab, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        self.notice.clear();
        self.updates.confirm = None;
        match tab {
            Tab::Plugins => {
                self.refresh()?;
                self.tab = tab;
                Ok(())
            }
            Tab::Console => self.open_terminal(w, cx),
            Tab::Updates => {
                if !self.data.find("update").is_some_and(|e| e.ready) {
                    self.refresh()?;
                    if !self.data.find("update").is_some_and(|e| e.ready) {
                        self.choose("update")?;
                        self.expanded = true;
                        return Err("请先启用并启动更新服务".into());
                    }
                }
                self.updates
                    .set(self.host().call("update", "update.list", json!({}))?)?;
                self.tab = tab;
                Ok(())
            }
        }
    }
    pub(super) fn poll(&mut self, cx: &mut Ctx) {
        if self.updates.snapshot["busy"] != true {
            return;
        }
        self.updates.timer += 1;
        if self.updates.timer < 3 {
            return;
        }
        self.updates.timer = 0;
        match self
            .host()
            .call("update", "update.list", json!({}))
            .and_then(|v| self.updates.set(v))
        {
            Ok(()) => {
                self.notice = self.updates.snapshot["message"].as_str().unwrap_or("").into();
                if self.updates.snapshot["busy"] == false {
                    if let Err(e) = self.refresh() {
                        self.notice = e;
                    }
                }
            }
            Err(e) => {
                self.notice = e;
                self.updates.snapshot["busy"] = false.into();
            }
        }
        cx.notify();
    }
    fn submit(&mut self, op: &str, ids: Vec<String>) -> Result<()> {
        if ids.is_empty() {
            return Err("尚未配置来源：选择组件，点击“编辑来源与设置”".into());
        }
        let result = self
            .host()
            .call("update", op, json!({"plugins":ids,"confirmed":true}))?;
        if result["queued"] != true {
            return Err("任务未被接受".into());
        }
        self.updates.confirm = None;
        self.updates.snapshot["busy"] = json!(true);
        self.notice = "任务已提交".into();
        Ok(())
    }
    fn policy(&mut self, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        let mut form = Editor::new("更新设置", "policy");
        (form.base, form.rev) = self.host().config("update")?;
        let id = &self.updates.current;
        let item = if id == "manager" {
            &form.base["manager"]
        } else {
            &form.base["plugins"][id]
        }
        .clone();
        for (name, key) in [
            ("本地目录或 github:组织/仓库", "source"),
            ("清单 SHA256", "sha256"),
            ("签名公钥", "public_key"),
            ("锁定版本（可留空）", "pin"),
        ] {
            form.add(name, item[key].as_str().unwrap_or_default(), w, cx)
        }
        let hours = form.base["check_hours"].as_u64().unwrap_or(24);
        form.add("全局检查间隔（小时）", &hours.to_string(), w, cx);
        form.add(
            "自动更新",
            if item["auto_update"] == true { "true" } else { "false" },
            w,
            cx,
        );
        self.updates.policy = Some(form);
        Ok(())
    }
    fn save_policy(&mut self, cx: &Ctx) -> Result<()> {
        let form = self.updates.policy.as_ref().ok_or("未打开设置")?;
        let values: Vec<_> = (0..6).map(|i| form.value(i, cx).trim().to_string()).collect();
        let patch = group_kit::ops::update_patch(&form.base, &self.updates.current, &values)?;
        self.host().patch("update", form.rev, patch, "commit")?;
        self.updates.policy = None;
        self.updates
            .set(self.host().call("update", "update.list", json!({}))?)?;
        self.notice = "已保存更新设置".into();
        Ok(())
    }
    pub(super) fn packages(&self, cx: &mut Ctx) -> Div {
        let u = &self.updates;
        let busy = u.snapshot["busy"] == true;
        let mut top = row()
            .p_4()
            .gap_3()
            .child(head("安装与更新"))
            .child(fill())
            .child(action(
                "history",
                if u.history.is_none() {
                    "历史记录"
                } else {
                    "返回列表"
                },
                false,
                cx,
                |ui, _, _| {
                    if ui.updates.history.take().is_none() {
                        let log = ui.host().call("update", "update.history", json!({}))?;
                        ui.updates.history =
                            Some(log.as_str().filter(|s| !s.is_empty()).unwrap_or("暂无更新记录").into());
                    }
                    Ok(())
                },
            ));
        if busy {
            top = top.child(label(format!("处理中  {}%", u.snapshot["progress"]), BLUE));
        } else if u.history.is_none() && u.policy.is_none() {
            top = top.child(action("check", "检查更新", true, cx, |ui, _, _| {
                let ids = ui
                    .updates
                    .rows()
                    .iter()
                    .filter(|r| r["configured"] == true)
                    .filter_map(|r| r["id"].as_str().map(str::to_owned))
                    .collect();
                ui.submit("update.check", ids)
            }));
        }
        let parent = col()
            .mt_3()
            .flex_1()
            .bg(rgb(WHITE))
            .rounded_lg()
            .overflow_hidden()
            .child(top)
            .child(rule());
        if let Some(log) = &u.history {
            return parent.child(col().flex_1().p_5().id("log").overflow_y_scroll().child(log.clone()));
        }
        let mut list = col().flex_1().id("versions").overflow_y_scroll();
        for r in u.rows() {
            let id = r["id"].as_str().unwrap_or_default().to_owned();
            let name = self
                .data
                .find(&id)
                .map(|e| e.name.as_str())
                .unwrap_or(if id == "manager" { "PlugHelm" } else { &id });
            let color = if r.get("error").is_some() {
                ORANGE
            } else if r["upgrade_available"] == true {
                BLUE
            } else {
                MUTED
            };
            let status = r["message"].as_str().unwrap_or(if r["configured"] == true {
                "未检查"
            } else {
                "未设置来源"
            });
            list = list.child(
                version_row(
                    [
                        name,
                        r["current"].as_str().unwrap_or("未安装"),
                        r["latest"].as_str().unwrap_or("—"),
                        status,
                    ],
                    color,
                )
                .id(SharedString::from(format!("pkg-{id}")))
                .cursor_pointer()
                .when(u.current == id, |d| d.bg(rgb(0xe5f1ff)))
                .hover(|d| d.bg(rgb(BG)))
                .on_click(cx.listener(move |ui, _, _, cx| {
                    ui.updates.current = id.clone();
                    ui.updates.policy = None;
                    ui.updates.confirm = None;
                    ui.notice.clear();
                    cx.notify()
                })),
            );
        }
        let table = col()
            .flex_1()
            .child(version_row(["组件", "当前版本", "可用版本", "状态"], MUTED))
            .child(list);
        parent.child(
            col().flex_row().flex_1().child(table).child(
                col()
                    .w(px(344.))
                    .border_l_1()
                    .border_color(rgb(LINE))
                    .p_4()
                    .gap_3()
                    .id("package-details")
                    .overflow_y_scroll()
                    .child(self.package_detail(cx)),
            ),
        )
    }
    fn package_detail(&self, cx: &mut Ctx) -> Div {
        let u = &self.updates;
        let id = &u.current;
        let Some(r) = u.rows().iter().find(|r| r["id"] == *id) else {
            return label("无可用组件", MUTED);
        };
        let mut d = col().gap_2().child(head(id.clone()));
        if let Some(form) = &u.policy {
            for (i, (name, f)) in form.values.iter().enumerate() {
                if i == 5 {
                    let enabled = get(f, cx) == "true";
                    let f = f.clone();
                    d = d.child(action(
                        "auto",
                        if enabled {
                            "自动更新：已开启"
                        } else {
                            "自动更新：已关闭"
                        },
                        false,
                        cx,
                        move |_, w, cx| {
                            set(&f, if enabled { "false" } else { "true" }, w, cx);
                            Ok(())
                        },
                    ))
                } else {
                    d = d.child(label(name.clone(), MUTED)).child(Input::new(f));
                }
            }
            return d.child(
                row()
                    .gap_2()
                    .child(action("save-policy", "保存设置", true, cx, |ui, _, cx| {
                        ui.save_policy(cx)
                    }))
                    .child(action("discard", "取消", false, cx, |ui, _, _| {
                        ui.updates.policy = None;
                        Ok(())
                    })),
            );
        }
        if let Some((op, ids)) = &u.confirm {
            let targets = ids.clone();
            let cmd = *op;
            let verb = match cmd {
                "update.apply" => "更新",
                "update.install" => "安装",
                "update.remove" => "卸载",
                _ => "回滚",
            };
            return d
                .child(label(format!("确认{verb}：{}？", ids.join(", ")), INK))
                .child(action("confirm", "确认执行", true, cx, move |ui, _, _| {
                    ui.submit(cmd, targets.clone())
                }))
                .child(action("cancel", "取消", false, cx, |ui, _, _| {
                    ui.updates.confirm = None;
                    Ok(())
                }));
        }
        if u.snapshot["busy"] == true {
            return d.child(label("正在处理，请稍候…", BLUE));
        }
        if let Some(msg) = r["message"].as_str() {
            d = d.child(label(msg.to_string(), BLUE))
        }
        let installed = r["current"].is_string();
        let configured = r["configured"] == true;
        let mut ops = vec![];
        if configured {
            d = d.child(action("one", "检查此组件", true, cx, |ui, _, _| {
                ui.submit("update.check", vec![ui.updates.current.clone()])
            }));
            if !installed {
                ops.push(("update.install", "安装"))
            } else if r["upgrade_available"] == true {
                ops.push(("update.apply", "立即更新"))
            }
        }
        if r["backup"] == true {
            ops.push(("update.rollback", "回滚"))
        }
        if installed && !matches!(id.as_str(), "manager" | "update" | "control") {
            ops.push(("update.remove", "卸载"))
        }
        for (cmd, name) in ops {
            d = d.child(action(cmd, name, false, cx, move |ui, _, _| {
                ui.updates.confirm = Some((cmd, vec![ui.updates.current.clone()]));
                Ok(())
            }))
        }
        d.child(rule())
            .child(label(
                if configured {
                    "已设置更新来源"
                } else {
                    "需提供更新来源和校验信息"
                },
                MUTED,
            ))
            .child(label(
                if r["auto_update"] == true {
                    "自动更新：开启"
                } else {
                    "自动更新：关闭"
                },
                INK,
            ))
            .child(action(
                "policy",
                "编辑来源与设置",
                !configured,
                cx,
                |ui, w, cx| ui.policy(w, cx),
            ))
    }
}
fn version_row(cells: [&str; 4], color: u32) -> Div {
    let mut d = row().gap_2().h(px(49.)).flex_shrink_0().px_4();
    for (i, text) in cells.into_iter().enumerate() {
        d = d.child(
            label(text.to_owned(), if i == 3 { color } else { INK })
                .truncate()
                .when(i == 0, |d| d.flex_1())
                .when(i != 0, |d| d.w(px(if i == 3 { 134. } else { 95. }))),
        );
    }
    d
}
