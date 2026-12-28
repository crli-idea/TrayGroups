use super::*;
pub(super) struct Editor {
    pub name: String,
    pub op: &'static str,
    pub values: Vec<(String, Field)>,
    pub base: Value,
    pub rev: u64,
    pub targets: Vec<String>,
}
impl Editor {
    pub fn new(name: &str, op: &'static str) -> Self {
        Self {
            name: name.into(),
            op,
            values: vec![],
            base: Value::Null,
            rev: 0,
            targets: vec![],
        }
    }
    pub fn add(&mut self, key: &str, value: &str, w: &mut Window, cx: &mut Ctx) {
        self.values.push((key.into(), input(w, cx, key, value)))
    }
    pub fn value(&self, n: usize, cx: &App) -> String {
        get(&self.values[n].1, cx)
    }
    pub fn render(&self, view: &ui::View, cx: &mut Ctx) -> Div {
        let mut d = col().gap_3();
        for (i, (name, f)) in self.values.iter().enumerate() {
            d = d.child(label(name.clone(), MUTED));
            if self.op == "settings" {
                let field = &view.settings.fields[i];
                if field.kind == "bool" || field.kind == "select" {
                    let options = if field.kind == "bool" {
                        vec!["false".to_string(), "true".to_string()]
                    } else {
                        field.choices.clone()
                    };
                    let value = get(f, cx);
                    for choice in options {
                        let field = f.clone();
                        let t = match choice.as_str() {
                            "true" => "是".to_owned(),
                            "false" => "否".to_owned(),
                            _ => choice.clone(),
                        };
                        d = d.child(action(
                            format!("choice-{i}-{choice}"),
                            t,
                            choice == value,
                            cx,
                            move |_, w, cx| {
                                set(&field, &choice, w, cx);
                                Ok(())
                            },
                        ));
                    }
                    continue;
                }
                d = d.child(Input::new(f));
                if matches!(field.kind.as_str(), "file" | "directory") {
                    let dir = field.kind == "directory";
                    let field = f.clone();
                    d = d.child(action(format!("browse{i}"), "浏览…", false, cx, move |_, w, cx| {
                        let prompt = cx.prompt_for_paths(PathPromptOptions {
                            files: !dir,
                            directories: dir,
                            multiple: false,
                            prompt: None,
                        });
                        let field = field.clone();
                        cx.spawn_in(w, async move |this, cx| {
                            if let Ok(Ok(Some(paths))) = prompt.await {
                                if let Some(path) = paths.first() {
                                    let _ = this.update_in(cx, |_, w, cx| set(&field, &path.to_string_lossy(), w, cx));
                                }
                            }
                        })
                        .detach();
                        Ok(())
                    }));
                }
            } else {
                d = d.child(Input::new(f));
            }
        }
        if !self.targets.is_empty() {
            d = d.child(label(self.targets.join("、"), MUTED))
        }
        let caption = if self.op == "delete" {
            "确认删除，保留成员"
        } else if self.values.is_empty() {
            "确认执行"
        } else {
            "保存"
        };
        d.child(action("save", caption, true, cx, |ui, _, cx| ui.commit(cx, false)))
            .when(self.op == "settings", |d| {
                d.child(action(
                    "stage",
                    "暂存，下次启动时验证",
                    false,
                    cx,
                    |ui, _, cx| ui.commit(cx, true),
                ))
            })
            .child(action("cancel", "取消", false, cx, |ui, _, _| {
                ui.editor = None;
                Ok(())
            }))
    }
}
impl Desk {
    pub(super) fn group_actions(&self, cx: &mut Ctx) -> Div {
        let mut d = col().gap_2().child(action("new", "新建分组", false, cx, |ui, w, cx| {
            ui.group_editor("create", w, cx)
        }));
        if !matches!(self.group.as_str(), "" | "@") {
            for (op, t) in [("rename", "重命名"), ("move", "移动分组"), ("delete", "删除分组")] {
                d = d.child(action(op, t, false, cx, move |ui, w, cx| ui.group_editor(op, w, cx)));
            }
            d = d.child(rule()).child(label("批量操作 · 包含子组", MUTED));
            for (op, t) in [
                ("enable", "启用"),
                ("disable", "禁用"),
                ("start", "启动"),
                ("stop", "停止"),
                ("restart", "重启"),
                ("reload", "重载配置"),
                ("update.check", "检查更新"),
                ("update.install", "安装"),
                ("update.apply", "更新"),
                ("update.remove", "卸载"),
                ("auto", "开启自动更新"),
                ("manual", "关闭自动更新"),
            ] {
                d = d.child(action(op, t, false, cx, move |ui, _, _| {
                    let mut editor = Editor::new(&format!("确认整组{t}"), op);
                    editor.targets = ui.data.root.find(&ui.group)?.members();
                    if editor.targets.is_empty() {
                        return Err("分组为空".into());
                    }
                    if !ui.query.is_empty() {
                        return Err("请先清空搜索，再操作整组".into());
                    }
                    ui.editor = Some(editor);
                    Ok(())
                }))
            }
        }
        d
    }
    pub(super) fn settings(&mut self, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        let mut editor = Editor::new("插件设置", "settings");
        (editor.base, editor.rev) = self.host().config(&self.selected)?;
        for field in &self.view.settings.fields {
            let v = &editor.base[&field.key];
            let value =
                v.as_str()
                    .map(str::to_string)
                    .unwrap_or_else(|| if v.is_null() { String::new() } else { v.to_string() });
            let hint = match field.kind.as_str() {
                "bool" => "true / false".to_string(),
                "select" => field.choices.join(" / "),
                _ => field.unit.clone().unwrap_or_default(),
            };
            editor.add(&format!("{}  {hint}", field.label), &value, w, cx);
        }
        self.editor = Some(editor);
        Ok(())
    }
    pub(super) fn group_editor(&mut self, op: &'static str, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        let mut e = Editor::new(
            match op {
                "create" => "新建分组",
                "rename" => "重命名",
                "delete" => "删除分组",
                _ => "选择目标组",
            },
            op,
        );
        if op == "create" {
            e.add("标识（小写字母开头）", "", w, cx);
            e.add("显示名称", "", w, cx);
        }
        if op == "rename" {
            e.add("显示名称", &self.data.root.find(&self.group)?.name, w, cx);
        }
        if op == "delete" {
            e.targets.push(self.group.clone());
        }
        self.editor = Some(e);
        Ok(())
    }
    pub(super) fn destinations(&self, cx: &mut Ctx) -> Div {
        let mut d = col().gap_2();
        for path in std::iter::once("").chain(self.data.paths.iter().map(|p| p.0.as_str())) {
            let dest = path.to_string();
            d = d.child(action(
                format!("dest-{path}"),
                if path.is_empty() { "顶层" } else { path }.to_owned(),
                false,
                cx,
                move |ui, _, _| {
                    let source = if ui.selected.is_empty() {
                        &ui.group
                    } else {
                        &ui.selected
                    };
                    ui.move_to(&source.clone(), &dest)
                },
            ))
        }
        d
    }
    pub(super) fn move_to(&mut self, source: &str, target: &str) -> Result<()> {
        let target = target.trim_start_matches('/');
        let group = source.starts_with('/');
        let mut draft = self.data.root.clone();
        draft.plugins.clear();
        draft.edit(
            if group { "move" } else { "assign" },
            source.trim_start_matches('/'),
            if target == "@" { "" } else { target },
            usize::MAX,
        )?;
        draft.save(self.host(), self.data.rev)?;
        self.group.clear();
        self.editor = None;
        self.refresh()?;
        self.notice = "分组已更新".into();
        Ok(())
    }
    pub(super) fn lifecycle(&mut self, op: &str) -> Result<()> {
        let ids = self
            .editor
            .as_ref()
            .map(|e| e.targets.clone())
            .unwrap_or_else(|| vec![self.selected.clone()]);
        let (valid, skip): (Vec<_>, Vec<_>) = ids.into_iter().partition(|id| {
            self.data
                .find(id)
                .is_some_and(|e| e.actions().iter().any(|(k, _)| *k == op))
        });
        let reports = self.host().change(op, &valid, &self.data.rows, false)?;
        let mut messages: Vec<_> = skip.iter().map(|id| format!("{id}: 不适用")).collect();
        for report in reports.as_array().ok_or("无结果")? {
            messages.push(format!(
                "{}: {}",
                report["plugin"].as_str().unwrap_or_default(),
                report["error"].as_str().unwrap_or("完成")
            ))
        }
        self.refresh()?;
        self.editor = None;
        self.notice = messages.join("    ");
        Ok(())
    }
    pub(super) fn commit(&mut self, cx: &mut Ctx, stage: bool) -> Result<()> {
        let e = self.editor.as_ref().ok_or("未选择")?;
        match e.op {
            "settings" => {
                let mut patch = json!({});
                for (i, f) in self.view.settings.fields.iter().enumerate() {
                    let value = f.parse(&e.value(i, cx))?;
                    if value != e.base[&f.key] {
                        patch[&f.key] = value
                    }
                }
                if patch == json!({}) {
                    self.editor = None;
                    self.notice = "设置未变化".into();
                    return Ok(());
                }
                let r = self
                    .host()
                    .patch(&self.selected, e.rev, patch, if stage { "stage" } else { "commit" })?;
                self.notice = if r["pending"] == true {
                    "已暂存，等待验证"
                } else {
                    "已应用"
                }
                .into();
            }
            "rename" | "create" | "delete" => {
                let mut draft = self.data.root.clone();
                draft.plugins.clear();
                let path = self.group.trim_start_matches('/');
                let (key, name) = match e.op {
                    "create" => {
                        let id = e.value(0, cx);
                        if !group_kit::groups::valid(&id) {
                            return Err("分组标识需以小写字母开头".into());
                        }
                        let key = if matches!(path, "@" | "") {
                            id
                        } else {
                            format!("{path}/{id}")
                        };
                        (key, e.value(1, cx))
                    }
                    "rename" => (path.to_owned(), e.value(0, cx)),
                    _ => (path.to_owned(), String::new()),
                };
                draft.edit(e.op, &key, name.trim(), usize::MAX)?;
                draft.save(self.host(), self.data.rev)?;
                if e.op == "delete" {
                    self.group.clear();
                }
                self.notice = "分组已保存".into();
            }
            "auto" | "manual" => {
                self.host().automatic(&e.targets, e.op == "auto", false)?;
                self.notice = "策略已保存".into();
            }
            op if op.starts_with("update.") => {
                if op == "update.remove" && e.targets.iter().any(|s| matches!(s.as_str(), "control" | "update")) {
                    return Err("无法整组卸载管理工具".into());
                }
                self.host()
                    .call("update", op, json!({"plugins":e.targets,"confirmed":true}))?;
                self.notice = "已提交，请在安装与更新中查看进度".into()
            }
            op => return self.lifecycle(op),
        }
        self.editor = None;
        self.refresh()
    }
    pub(super) fn open_selected(&mut self, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        if self.data.find(&self.selected).is_some_and(|e| e.enabled) {
            if let Some((cmd, _)) = self
                .data
                .commands(&self.selected, &self.view.menu)
                .into_iter()
                .find(|(c, _)| c.ends_with(".open"))
            {
                return self.invoke(&cmd, w, cx);
            }
        }
        if !self.view.settings.fields.is_empty() {
            self.settings(w, cx)?
        }
        Ok(())
    }
    pub(super) fn invoke(&mut self, cmd: &str, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        match cmd {
            "control.open" if self.selected == "control" => self.choose(""),
            "cli.open" if self.selected == "cli" => self.switch(Tab::Console, w, cx),
            "update.open" if self.selected == "update" => self.switch(Tab::Updates, w, cx),
            _ => {
                self.host().call(&self.selected, cmd, json!({}))?;
                self.notice = "命令已执行".into();
                self.refresh()
            }
        }
    }
}
