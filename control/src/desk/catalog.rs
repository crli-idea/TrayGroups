use super::*;
#[derive(Clone)]
struct Drag(String);
impl Render for Drag {
    fn render(&mut self, _: &mut Window, _: &mut Context<Self>) -> impl IntoElement {
        label(self.0.clone(), BLUE).bg(rgb(WHITE)).rounded_md().p_2()
    }
}
fn block() -> Div {
    col()
        .bg(rgb(WHITE))
        .border_1()
        .border_color(rgb(LINE))
        .rounded_lg()
        .overflow_hidden()
}
pub(super) fn cell(t: impl Into<SharedString>, size: f32, c: u32) -> Div {
    label(t, c).w(px(size)).truncate().flex_shrink_0()
}
fn table_row() -> Div {
    row().px_4().gap_2().h(px(48.)).flex_shrink_0()
}
pub(super) fn badge(state: &str) -> Div {
    let (fg, bg) = match state {
        "运行中" => (GREEN, 0xdef6ee),
        "按需" => (PURPLE, 0xf1ecff),
        "异常" => (ORANGE, 0xfff0dc),
        _ => (MUTED, 0xeff2f6),
    };
    label(format!("●  {state}"), fg)
        .text_xs()
        .bg(rgb(bg))
        .rounded_md()
        .px_2()
        .py_1()
}
impl Desk {
    pub(super) fn catalog(&self, cx: &mut Ctx) -> Div {
        let mut counts = [0; 5];
        let q = &self.query;
        let mut rows = vec![];
        for e in &self.data.entries {
            if self.group == "@" && !e.group.is_empty() {
                continue;
            }
            if !matches!(self.group.as_str(), "" | "@")
                && e.group != self.group
                && !e.group.starts_with(&format!("{}/", self.group))
            {
                continue;
            }
            if !e.matches(q) && !self.data.group(&e.group).to_lowercase().contains(q) {
                continue;
            }
            counts[0] += usize::from(e.installed);
            counts[1] += usize::from(e.ready);
            counts[2] += usize::from(e.enabled && !e.ready && matches!(e.mode, "按需" | "一次性"));
            counts[3] += usize::from(e.state == "已禁用");
            counts[4] += usize::from(self.updates.available(&e.id));
            rows.push(e);
        }
        let mut band = row()
            .bg(rgb(WHITE))
            .rounded_lg()
            .border_1()
            .border_color(rgb(LINE))
            .py_3()
            .flex_shrink_0();
        for (i, (t, c)) in [
            ("已安装", BLUE),
            ("运行中", GREEN),
            ("按需待命", PURPLE),
            ("已禁用", MUTED),
            ("可更新", ORANGE),
        ]
        .iter()
        .enumerate()
        {
            let n = if i == 4 && !self.updates.checked() {
                "—".to_string()
            } else {
                counts[i].to_string()
            };
            band = band.child(
                col()
                    .flex_1()
                    .pl_5()
                    .border_color(rgb(LINE))
                    .when(i > 0, |d| d.border_l_1())
                    .child(label(format!("●  {t}"), *c))
                    .child(label(n, INK).text_size(px(30.))),
            );
        }
        let mut table = col().flex_1().child(
            table_row()
                .child(
                    label(
                        if self.reverse {
                            "插件名称  ↓"
                        } else {
                            "插件名称  ↑"
                        },
                        MUTED,
                    )
                    .flex_1()
                    .id("sort")
                    .cursor_pointer()
                    .on_click(cx.listener(|ui, _, _, cx| {
                        ui.reverse = !ui.reverse;
                        cx.notify()
                    })),
                )
                .child(cell("当前版本", 84., MUTED))
                .child(cell("PID", 76., MUTED))
                .child(cell("状态", 108., MUTED)),
        );
        let mut list = col().flex_1().id("plugins").overflow_y_scroll();
        if rows.is_empty() {
            list = list.child(label("没有匹配的插件", MUTED).p_5())
        }
        let mut start = 0;
        while start < rows.len() {
            let path = &rows[start].group;
            let end = start + rows[start..].iter().take_while(|e| e.group == *path).count();
            let entries = &mut rows[start..end];
            entries.sort_by_key(|e| e.name.as_str());
            if self.reverse {
                entries.reverse()
            }
            let title = path
                .split('/')
                .filter(|s| !s.is_empty())
                .fold((String::new(), vec![]), |(p, mut v), k| {
                    let key = format!("{p}/{k}");
                    v.push(self.data.group(&key));
                    (key, v)
                })
                .1
                .join("  /  ");
            list = list.child(
                label(
                    format!(
                        "▪   {}      {} 项",
                        if title.is_empty() { "未分组" } else { &title },
                        entries.len()
                    ),
                    BLUE,
                )
                .bg(rgb(0xeff6ff))
                .text_sm()
                .px_4()
                .py_1()
                .flex_shrink_0(),
            );
            for entry in entries {
                list = list.child(self.plugin_row(entry, cx))
            }
            start = end;
        }
        table = table.child(list);
        let mut body = block().flex_row().flex_1().child(self.groups(cx)).child(table);
        if self.editor.is_some() || !self.selected.is_empty() || self.expanded {
            body = body.child(self.sidebar(cx))
        }
        col().flex_1().gap_3().pt_3().child(band).child(body)
    }
    fn plugin_row(&self, e: &Entry, cx: &mut Ctx) -> Stateful<Div> {
        let id = e.id.clone();
        let right = id.clone();
        let color = if e.ready { GREEN } else { BLUE };
        let name = row()
            .gap_2()
            .flex_1()
            .min_w_0()
            .overflow_hidden()
            .child(
                row()
                    .size(px(28.))
                    .rounded_md()
                    .justify_center()
                    .bg(rgb(0xe4f0fe))
                    .text_color(rgb(color))
                    .child(e.id[..1].to_ascii_uppercase()),
            )
            .child(label(e.name.clone(), INK).truncate())
            .child(label(e.id.clone(), MUTED).text_xs().truncate());
        table_row()
            .id(SharedString::from(format!("row-{id}")))
            .cursor_pointer()
            .when(self.selected == id, |v| v.bg(rgb(0xe5f1ff)))
            .hover(|v| v.bg(rgb(0xeaf4ff)))
            .child(name)
            .child(cell(e.version.clone(), 84., INK))
            .child(cell(e.pid.clone(), 76., MUTED))
            .child(row().w(px(108.)).justify_between().child(badge(e.state)).child(
                div().px_1().child("•••").id("more").on_click(cx.listener({
                    let id = id.clone();
                    move |ui, _, _, cx| {
                        cx.stop_propagation();
                        let r = ui.choose(&id);
                        ui.expanded = true;
                        ui.finish(r, cx)
                    }
                })),
            ))
            .on_mouse_down(
                MouseButton::Right,
                cx.listener(move |ui, _, _, cx| {
                    let r = ui.choose(&right);
                    ui.expanded = true;
                    ui.finish(r, cx)
                }),
            )
            .on_drag(Drag(id.clone()), |d, _, _, cx| cx.new(|_| d.clone()))
            .on_click(cx.listener(move |ui, ev: &ClickEvent, w, cx| {
                let r = ui.choose(&id).and_then(|_| {
                    if ev.click_count() == 2 {
                        ui.open_selected(w, cx)
                    } else {
                        Ok(())
                    }
                });
                ui.finish(r, cx);
            }))
    }
    fn groups(&self, cx: &mut Ctx) -> Div {
        let mut list = col().id("groups").flex_1().overflow_y_scroll();
        let mut nodes = vec![("".into(), "全部插件".into(), 0)];
        nodes.extend(self.data.paths.iter().cloned());
        if !self.data.root.plugins.is_empty() {
            nodes.push(("@".into(), "未分组".into(), 0))
        }
        for (path, name, level) in nodes {
            if self.hidden.iter().any(|p| path.starts_with(&format!("{p}/"))) {
                continue;
            }
            let all = path.is_empty();
            let root = if path == "@" {
                &self.data.root
            } else {
                self.data.root.find(&path).unwrap()
            };
            let count = if path == "@" {
                root.plugins.len()
            } else {
                root.members().len()
            };
            let toggle = path.clone();
            let dest = path.clone();
            let menu = path.clone();
            let mut item = row()
                .id(SharedString::from(format!("group-{path}")))
                .pl(px(10. + level as f32 * 12.))
                .pr_2()
                .gap_1()
                .h(px(38.))
                .flex_shrink_0()
                .rounded_md()
                .cursor_pointer()
                .when(path == self.group, |v| v.bg(rgb(0xe4f0fe)).text_color(rgb(BLUE)))
                .hover(|v| v.bg(rgb(0xeaf4ff)));
            if !all && path != "@" && !root.groups.is_empty() {
                item = item.child(
                    div()
                        .id("toggle")
                        .w(px(18.))
                        .child(if self.hidden.contains(&path) { "›" } else { "⌄" })
                        .on_click(cx.listener(move |ui, _, _, cx| {
                            cx.stop_propagation();
                            if ui.hidden.contains(&toggle) {
                                ui.hidden.retain(|s| s != &toggle)
                            } else {
                                ui.hidden.push(toggle.clone())
                            }
                            cx.notify()
                        })),
                )
            }
            if !all && path != "@" {
                item = item.on_drag(Drag(path.clone()), |d, _, _, cx| cx.new(|_| d.clone()))
            }
            list = list.child(
                item.child(div().flex_1().truncate().child(name))
                    .child(label(count.to_string(), MUTED).text_xs())
                    .on_drop(cx.listener(move |ui, d: &Drag, _, cx| {
                        let result = ui.move_to(&d.0, &dest);
                        ui.finish(result, cx);
                    }))
                    .on_mouse_down(
                        MouseButton::Right,
                        cx.listener(move |ui, _, _, cx| {
                            ui.select_group(&menu, true);
                            cx.notify()
                        }),
                    )
                    .on_click(cx.listener(move |ui, _, _, cx| {
                        ui.select_group(&path, false);
                        cx.notify()
                    })),
            );
        }
        col()
            .w(px(206.))
            .border_r_1()
            .border_color(rgb(LINE))
            .p_3()
            .gap_2()
            .child(row().justify_between().child(label("分组", MUTED)).child(action(
                "edit",
                "管理",
                false,
                cx,
                |ui, _, _| {
                    ui.selected.clear();
                    ui.expanded = true;
                    ui.editor = None;
                    Ok(())
                },
            )))
            .child(list)
            .child(action("add", "＋ 新建分组", false, cx, |ui, w, cx| {
                ui.group_editor("create", w, cx)
            }))
    }
    fn select_group(&mut self, path: &str, menu: bool) {
        self.group = path.into();
        self.selected.clear();
        self.editor = None;
        self.expanded = menu;
        self.notice.clear();
    }
}
