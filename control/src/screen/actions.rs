use super::*;
impl Screen<'_> {
    pub(super) fn lifecycle(&mut self, n: u16) -> Result<()> {
        let op = LIFECYCLE[n as usize - 10];
        let mut ids = if self.selected.starts_with('/') {
            self.root.find(&self.selected)?.members()
        } else {
            vec![self.selected.clone()]
        };
        if ids.len() > 1 && !confirm(self.w.hwnd, &format!("{}：{}？", read(self.w.get(n)), ids.join(", "))) {
            return Ok(());
        }
        ids.sort_by_key(|id| id == "control");
        let result = self.host.change(op, &ids, &self.rows, false)?;
        let results = result.as_array().unwrap();
        if ids.len() > 1 || results.iter().any(|v| v.get("error").is_some()) {
            let report = results
                .iter()
                .map(|v| {
                    format!(
                        "{}: {}",
                        v["plugin"].as_str().unwrap_or(""),
                        v["error"].as_str().unwrap_or("完成")
                    )
                })
                .collect::<Vec<_>>();
            notify(self.w.hwnd, &report.join("\n"))
        }
        self.refresh()
    }
    pub(super) fn drop_at(&mut self, i: usize) -> Result<()> {
        let Some(key) = self.tree.keys.get(i) else {
            return Ok(());
        };
        let from = &self.selected;
        if key == from {
            return Ok(());
        }
        let mut draft = self.root.clone();
        draft.plugins.clear();
        let group = from.starts_with('/');
        let (parent, pos) = if let Some(path) = key.strip_prefix('/') {
            if group {
                let (parent, target) = path.rsplit_once('/').unwrap_or(("", path));
                let siblings = &draft.find(parent)?.groups;
                let pos = siblings.iter().position(|g| g.id == target).ok_or("missing_target")?;
                (parent.to_owned(), pos)
            } else {
                (path.to_owned(), usize::MAX)
            }
        } else {
            crate::tree::locate(&draft, key, String::new()).unwrap_or_default()
        };
        draft.edit(
            if group { "move" } else { "assign" },
            from.trim_start_matches('/'),
            &parent,
            pos,
        )?;
        draft.save(self.host, self.rev)?;
        self.refresh()
    }
    pub(super) fn group(&mut self, id: u16) -> Result<()> {
        let key = self.selected.trim_start_matches('/');
        let path = read(self.w.get(30));
        let name = read(self.w.get(31));
        let child = format!("{key}/{path}");
        let (op, source, dest) = match id {
            24 => ("create", child.as_str(), name.as_str()),
            25 => ("rename", key, name.as_str()),
            26 if confirm(self.w.hwnd, "删除分组并保留成员？") => ("delete", key, ""),
            27 if !path.is_empty() => (
                if self.selected.starts_with('/') {
                    "move"
                } else {
                    "assign"
                },
                key,
                path.trim_start_matches('/'),
            ),
            28 => ("create", path.as_str(), name.as_str()),
            _ => return Ok(()),
        };
        let mut draft = self.root.clone();
        draft.plugins.clear();
        draft.edit(op, source, dest, usize::MAX)?;
        draft.save(self.host, self.rev)?;
        self.refresh()
    }
    pub(super) fn packages(&self, id: u16) -> Result<()> {
        let ids = self.root.find(&self.selected)?.members();
        if ids.is_empty() {
            return Err("空组".into());
        }
        if id != 50 && !confirm(self.w.hwnd, &format!("{}：{}？", read(self.w.get(id)), ids.join(", "))) {
            return Ok(());
        }
        if id >= 54 {
            self.host.automatic(&ids, id == 54, false)?;
            text(self.w.get(4), "已保存整组更新策略")
        } else {
            let cmd = ["update.check", "update.install", "update.apply", "update.remove"][id as usize - 50];
            self.host
                .call("update", cmd, group_kit::json!({"plugins":ids,"confirmed":true}))?;
            text(self.w.get(4), "已提交。请在“安装与更新”查看结果。")
        }
        Ok(())
    }
}
