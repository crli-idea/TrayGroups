mod window;
pub use window::open;
mod catalog;
mod details;
mod edit;
mod terminal;
mod views;
use crate::model::{Catalog, Entry};
use gpui_kit::{
    component::input::{Input, InputEvent, InputState},
    prelude::*,
    *,
};
use group_kit::{json, ui, Host, Result, Value};
use std::time::Duration;
const BLUE: u32 = 0x1569cb;
const INK: u32 = 0x192c44;
const MUTED: u32 = 0x596e88;
const GREEN: u32 = 0x108165;
const LINE: u32 = 0xdee6ef;
const BG: u32 = 0xeef4fa;
const WHITE: u32 = 0xffffff;
const PURPLE: u32 = 0x7251cd;
const ORANGE: u32 = 0xb66915;
type Ctx<'a> = Context<'a, Desk>;
type Field = Entity<InputState>;
fn row() -> Div {
    div().flex().items_center()
}
fn col() -> Div {
    div().flex().flex_col().min_h_0().min_w_0()
}
fn label(t: impl Into<SharedString>, color: u32) -> Div {
    div().text_color(rgb(color)).child(t.into())
}
fn head(t: impl Into<SharedString>) -> Div {
    label(t, INK).text_lg().font_weight(FontWeight::SEMIBOLD)
}
fn rule() -> Div {
    div().h_px().bg(rgb(LINE)).w_full().flex_shrink_0()
}
fn fill() -> Div {
    div().flex_1()
}
fn input(w: &mut Window, cx: &mut Ctx, hint: &str, value: &str) -> Field {
    cx.new(|cx| {
        InputState::new(w, cx)
            .placeholder(hint.to_owned())
            .default_value(value.to_owned())
    })
}
fn get(f: &Field, cx: &App) -> String {
    f.read(cx).value().to_string()
}
fn set(f: &Field, s: &str, w: &mut Window, cx: &mut Ctx) {
    f.update(cx, |v, cx| v.set_value(s.to_string(), w, cx));
}
fn action(
    id: impl Into<SharedString>,
    title: impl Into<SharedString>,
    primary: bool,
    cx: &mut Ctx,
    f: impl Fn(&mut Desk, &mut Window, &mut Ctx) -> Result<()> + 'static,
) -> Stateful<Div> {
    row()
        .id(id.into())
        .justify_center()
        .h(px(34.))
        .px_3()
        .rounded_md()
        .border_1()
        .flex_shrink_0()
        .border_color(rgb(if primary { BLUE } else { LINE }))
        .bg(rgb(if primary { BLUE } else { WHITE }))
        .text_color(rgb(if primary { WHITE } else { INK }))
        .cursor_pointer()
        .hover(move |v| v.bg(rgb(if primary { 0x115bb4 } else { 0xe4f0fe })))
        .child(title.into())
        .on_click(cx.listener(move |ui, _, w, cx| {
            let r = f(ui, w, cx);
            ui.finish(r, cx);
        }))
}
#[derive(Default, PartialEq, Clone, Copy)]
enum Tab {
    #[default]
    Plugins,
    Console,
    Updates,
}
#[derive(Default)]
struct Desk {
    host: Option<Host>,
    data: Catalog,
    tab: Tab,
    group: String,
    selected: String,
    notice: String,
    expanded: bool,
    search: Option<Field>,
    query: String,
    editor: Option<edit::Editor>,
    reverse: bool,
    hidden: Vec<String>,
    view: ui::View,
    console: terminal::Console,
    updates: views::Updates,
}
impl Desk {
    fn host(&self) -> &Host {
        self.host.as_ref().unwrap()
    }
    fn finish(&mut self, res: Result<()>, cx: &mut Ctx) {
        if let Err(e) = res {
            self.notice = format!("操作失败：{e}")
        }
        cx.notify();
    }
    fn refresh(&mut self) -> Result<()> {
        self.data = Catalog::load(self.host())?;
        if self.group != "@" && self.data.root.find(&self.group).is_err() {
            self.group.clear();
        }
        if !self.selected.is_empty() && self.data.find(&self.selected).is_none() {
            self.editor = None;
            self.selected.clear();
        }
        if self.editor.is_none() {
            self.view = if self.selected.is_empty() {
                ui::View::default()
            } else {
                self.host().view(&self.selected)?
            };
        }
        Ok(())
    }
    fn choose(&mut self, key: &str) -> Result<()> {
        self.tab = Tab::Plugins;
        self.editor = None;
        self.expanded = false;
        self.notice.clear();
        self.view = ui::View::default();
        if key.starts_with('/') || key.is_empty() {
            self.group = key.trim_end_matches('/').into();
            self.selected.clear();
        } else {
            let item = self.data.find(key).ok_or("找不到插件")?;
            if (self.group == "@" && !item.group.is_empty())
                || (!matches!(self.group.as_str(), "" | "@")
                    && !self.data.root.find(&self.group)?.members().contains(&item.id))
            {
                self.group.clear();
            }
            self.selected = key.into();
            self.view = self.host().view(key)?;
        }
        Ok(())
    }
    fn new(host: Host, key: String, w: &mut Window, cx: &mut Ctx) -> Self {
        let search = input(w, cx, "搜索插件、分组或 PID", "");
        cx.subscribe(&search, |ui, f, event: &InputEvent, cx| {
            if matches!(event, InputEvent::Change) {
                ui.query = get(&f, cx).trim().to_lowercase();
                cx.notify();
            }
        })
        .detach();
        let mut ui = Self {
            host: Some(host),
            search: Some(search),
            ..Default::default()
        };
        if let Err(e) = ui.refresh().and_then(|_| ui.choose(&key)) {
            ui.notice = e;
        }
        cx.spawn_in(w, async move |desk, cx| loop {
            cx.background_executor().timer(Duration::from_millis(250)).await;
            if desk
                .update_in(cx, |ui, w, cx| {
                    if let Some(id) = crate::REQUEST.lock().ok().and_then(|mut r| r.take()) {
                        w.activate_window();
                        if !id.is_empty() {
                            let result = ui.refresh().and_then(|_| ui.choose(&id));
                            ui.finish(result, cx);
                        }
                    }
                    ui.poll(cx);
                })
                .is_err()
            {
                break;
            }
        })
        .detach();
        ui
    }
    fn header(&self, cx: &mut Ctx) -> Div {
        let mut tabs = row().gap_6().h(px(46.)).flex_shrink_0();
        for (t, name) in [
            (Tab::Plugins, "插件管理"),
            (Tab::Console, "命令行"),
            (Tab::Updates, "安装与更新"),
        ] {
            let active = t == self.tab;
            tabs = tabs.child(
                row()
                    .id(name)
                    .cursor_pointer()
                    .h_full()
                    .text_color(rgb(if active { BLUE } else { MUTED }))
                    .border_b_2()
                    .border_color(rgb(if active { BLUE } else { BG }))
                    .child(name)
                    .on_click(cx.listener(move |ui, _, w, cx| {
                        let r = ui.switch(t, w, cx);
                        ui.finish(r, cx);
                    })),
            );
        }
        tabs = tabs
            .child(fill())
            .child(action("refresh", "刷新", false, cx, |ui, w, cx| {
                if (ui.tab == Tab::Plugins && ui.editor.is_some())
                    || (ui.tab == Tab::Updates && ui.updates.policy.is_some())
                {
                    return Err("请先保存或取消当前编辑".into());
                }
                ui.host().get("refresh", "")?;
                ui.refresh()?;
                ui.switch(ui.tab, w, cx)?;
                ui.notice = "已刷新".into();
                Ok(())
            }));
        let mut top = row()
            .h(px(52.))
            .gap_3()
            .child(
                row()
                    .rounded_lg()
                    .size(px(32.))
                    .justify_center()
                    .bg(rgb(BLUE))
                    .text_color(rgb(WHITE))
                    .child("▦"),
            )
            .child(head("PlugHelm"))
            .child(fill());
        if self.tab == Tab::Plugins {
            top = top
                .child(
                    div()
                        .w(px(375.))
                        .child(Input::new(self.search.as_ref().unwrap()).cleanable(true)),
                )
                .child(fill())
                .child(label("Ctrl + F", MUTED).text_xs());
        }
        col().flex_shrink_0().px_2().child(top).child(tabs)
    }
}
impl Render for Desk {
    fn render(&mut self, _: &mut Window, cx: &mut Ctx) -> impl IntoElement {
        let body = match self.tab {
            Tab::Plugins => self.catalog(cx),
            Tab::Console => self.terminal(cx),
            Tab::Updates => self.packages(cx),
        };
        col()
            .size_full()
            .bg(rgb(BG))
            .text_color(rgb(INK))
            .font_family("Microsoft YaHei UI")
            .text_size(px(14.))
            .px_4()
            .on_key_down(cx.listener(|ui, e: &KeyDownEvent, w, cx| {
                if e.keystroke.modifiers.control && e.keystroke.key == "f" && ui.tab == Tab::Plugins {
                    ui.search.as_ref().unwrap().update(cx, |s, cx| s.focus(w, cx))
                } else if e.keystroke.key == "escape" {
                    ui.editor = None;
                    ui.expanded = false;
                    cx.notify()
                }
            }))
            .child(self.header(cx))
            .child(body)
            .child(
                row()
                    .h(px(38.))
                    .flex_shrink_0()
                    .gap_4()
                    .text_xs()
                    .child(label("●  本机", GREEN))
                    .child(label("协议 v2", MUTED))
                    .child(
                        label(
                            self.notice.clone(),
                            if self.notice.contains("失败") { 0xb83a35 } else { BLUE },
                        )
                        .truncate(),
                    )
                    .child(fill())
                    .child(label(
                        format!(
                            "已安装 {} 项  /  共 {} 项",
                            self.data.rows.len(),
                            self.data.entries.len()
                        ),
                        MUTED,
                    )),
            )
    }
}
