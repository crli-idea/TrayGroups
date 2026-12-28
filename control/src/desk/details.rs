use super::catalog::{badge, cell};
use super::*;
impl Desk {
    pub(super) fn sidebar(&self, cx: &mut Ctx) -> Div {
        let mut detail = col()
            .w(px(301.))
            .flex_shrink_0()
            .border_l_1()
            .border_color(rgb(LINE))
            .p_4()
            .gap_3();
        let name = if let Some(editor) = &self.editor {
            editor.name.clone()
        } else if let Some(e) = self.data.find(&self.selected) {
            e.name.clone()
        } else {
            "分组管理".into()
        };
        detail = detail.child(row().gap_2().child(head(name).truncate()).child(fill()).child(action(
            "close",
            "×",
            false,
            cx,
            |ui, _, _| {
                if ui.editor.take().is_none() {
                    ui.selected.clear();
                    ui.expanded = false;
                }
                Ok(())
            },
        )));
        let content = if let Some(editor) = &self.editor {
            if matches!(editor.op, "move" | "assign") {
                self.destinations(cx)
            } else {
                editor.render(&self.view, cx)
            }
        } else if let Some(e) = self.data.find(&self.selected) {
            self.details(e, cx)
        } else {
            self.group_actions(cx)
        };
        detail.child(col().flex_1().id("details").overflow_y_scroll().child(content))
    }
    fn details(&self, e: &Entry, cx: &mut Ctx) -> Div {
        let mut d = col()
            .gap_3()
            .child(row().gap_2().child(badge(e.state)).child(label(e.id.clone(), MUTED)));
        if e.enabled && e.installed && e.id != "control" {
            for (i, (cmd, name)) in self.data.commands(&e.id, &self.view.menu).into_iter().enumerate() {
                d = d.child(action(cmd.clone(), name, i == 0, cx, move |ui, w, cx| {
                    ui.invoke(&cmd, w, cx)
                }))
            }
        }
        if !self.view.settings.fields.is_empty() {
            d = d.child(action("fields", "插件设置", false, cx, |ui, w, cx| {
                ui.settings(w, cx)
            }));
        }
        d = d.child(action(
            "ops",
            if self.expanded { "收起操作" } else { "更多操作" },
            false,
            cx,
            |ui, _, _| {
                ui.expanded = !ui.expanded;
                Ok(())
            },
        ));
        if self.expanded {
            for (op, name) in e.actions() {
                d = d.child(action(op, name, false, cx, move |ui, _, _| ui.lifecycle(op)));
            }
            d = d.child(action("assign", "移动到分组", false, cx, |ui, w, cx| {
                ui.group_editor("assign", w, cx)
            }));
        }
        d = d
            .child(rule())
            .child(label("运行信息", INK).font_weight(FontWeight::SEMIBOLD));
        for (key, value) in [
            ("运行模式", e.mode),
            ("当前版本", &e.version),
            ("进程 ID", &e.pid),
            ("所属分组", &self.data.group(&e.group)),
        ] {
            d = d.child(
                row()
                    .gap_2()
                    .child(cell(key, 89., MUTED))
                    .child(label(value.to_string(), INK).truncate()),
            );
        }
        if let Some(err) = group_kit::ops::lookup(&self.data.rows, &e.id).and_then(|r| r["error"].as_str()) {
            d = d.child(label(err.to_string(), ORANGE))
        }
        d
    }
}
