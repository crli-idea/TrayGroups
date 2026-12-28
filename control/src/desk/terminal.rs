use super::*;
use group_kit::command;
#[derive(Default)]
pub(super) struct Console {
    field: Option<Field>,
    log: std::collections::VecDeque<(String, String)>,
    scroll: ScrollHandle,
    running: bool,
}
impl Desk {
    pub(super) fn open_terminal(&mut self, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        if !self.data.find("cli").is_some_and(|e| e.installed && e.enabled) {
            return Err("请先启用命令行插件".into());
        }
        self.tab = Tab::Console;
        if self.console.field.is_none() {
            let f = input(w, cx, "输入 ph 命令，按 Enter 执行", "");
            cx.subscribe_in(&f, w, |ui, _, event: &InputEvent, w, cx| {
                if matches!(event, InputEvent::PressEnter { .. }) {
                    let r = ui.run_line(w, cx);
                    ui.finish(r, cx)
                }
            })
            .detach();
            self.console.field = Some(f);
            self.console.log.push_back((
                "tree".into(),
                group_kit::ops::lines(&self.data.root, &self.data.rows, 0).join("\n"),
            ));
        }
        self.console.field.as_ref().unwrap().update(cx, |v, cx| v.focus(w, cx));
        Ok(())
    }
    fn run_line(&mut self, w: &mut Window, cx: &mut Ctx) -> Result<()> {
        if self.console.running {
            return Err("上一条命令仍在执行".into());
        }
        let field = self.console.field.as_ref().ok_or("命令栏未打开")?;
        let line = get(field, cx);
        let mut args = command::words(&line)?;
        if args.first().is_some_and(|a| a == "ph") {
            args.remove(0);
        }
        if args.is_empty() {
            return Ok(());
        }
        set(field, "", w, cx);
        if args == ["quit"] {
            self.console.log.clear();
            return self.switch(Tab::Plugins, w, cx);
        }
        if args == ["clear"] {
            self.console.log.clear();
            return Ok(());
        }
        let host = self.host().clone();
        self.console.running = true;
        self.notice = "正在执行…".into();
        // No subprocess shell and no delegated credentials: control is the local caller.
        let task = cx.background_executor().spawn(async move {
            match command::run(&host, &args) {
                Ok(Value::String(t)) => t,
                Ok(v) => format!("{v:#}"),
                Err(e) => format!("错误：{e}"),
            }
        });
        cx.spawn(async move |this, cx| {
            let result = task.await;
            let _ = this.update(cx, |ui, cx| {
                ui.console.running = false;
                ui.notice.clear();
                if ui.console.log.len() >= 32 {
                    ui.console.log.pop_front();
                }
                ui.console.log.push_back((line, result.chars().take(32768).collect()));
                ui.console.scroll.scroll_to_bottom();
                let r = ui.refresh();
                ui.finish(r, cx)
            });
        })
        .detach();
        Ok(())
    }
    pub(super) fn terminal(&self, cx: &mut Ctx) -> Div {
        let mut log = col()
            .id("output")
            .flex_1()
            .overflow_y_scroll()
            .track_scroll(&self.console.scroll)
            .font_family("Consolas")
            .text_color(rgb(0xdfebfa))
            .gap_2();
        for (line, output) in &self.console.log {
            log = log
                .child(label(format!("ph › {line}"), 0x76d7bc).mt_2())
                .child(div().child(output.clone()))
        }
        let mut tools = col().w(px(300.)).p_6().gap_4().child(head("常用命令"));
        for (cmd, hint) in [
            ("tree", "查看插件分组"),
            ("list", "列出本机插件"),
            ("status update", "查看更新服务状态"),
            ("help", "查看全部命令"),
            ("quit", "返回插件管理"),
        ] {
            tools = tools
                .child(
                    col()
                        .id(cmd)
                        .gap_1()
                        .cursor_pointer()
                        .hover(|v| v.bg(rgb(BG)))
                        .child(label(cmd, BLUE).font_family("Consolas"))
                        .child(label(hint, MUTED))
                        .on_click(cx.listener(move |ui, _, w, cx| {
                            let field = ui.console.field.as_ref().unwrap();
                            set(field, cmd, w, cx);
                            field.update(cx, |v, cx| v.focus(w, cx));
                        })),
                )
                .child(rule())
        }
        let bar = row()
            .gap_3()
            .child(div().flex_1().child(Input::new(self.console.field.as_ref().unwrap())))
            .child(action("execute", "执行", true, cx, |ui, w, cx| ui.run_line(w, cx)));
        col()
            .flex_row()
            .flex_1()
            .mt_3()
            .rounded_lg()
            .overflow_hidden()
            .bg(rgb(WHITE))
            .child(
                col()
                    .flex_1()
                    .bg(rgb(0x172536))
                    .p_5()
                    .gap_3()
                    .child(
                        row()
                            .child(label("PlugHelm    /    本地会话", 0xa6c1dc))
                            .child(fill())
                            .child(action("clear", "清空输出", false, cx, |ui, _, _| {
                                ui.console.log.clear();
                                Ok(())
                            })),
                    )
                    .child(log)
                    .child(bar),
            )
            .child(tools)
    }
}
