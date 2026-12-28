mod actions;
use super::tree::{memory, Tree};
use group_kit::{
    ops::{lookup, title, LIFECYCLE},
    page::{self, show, Page},
    ui::windows::{form::Fields, *},
    Group, Host, Result, Value,
};
use windows_sys::Win32::UI::WindowsAndMessaging::*;

struct Screen<'a> {
    w: Window,
    host: &'a Host,
    tree: Tree,
    root: Group,
    rows: Vec<Value>,
    rev: u64,
    selected: String,
    fields: Option<Fields>,
    page: Option<Page>,
    base: Value,
    config_rev: u64,
}
pub fn run(host: &Host, id: &str) -> Result<()> {
    let w = Window::new("PlugHelm · 插件管理", 850, 610)?;
    page::position(&w, host, "control", false);
    super::tree::drag_enabled(w.tree(1));
    w.label(2, "");
    w.label(3, "");
    w.label(4, "");
    w.toolbar(10, &["启用", "禁用", "启动", "停止", "重启", "重载"]);
    for (i, s) in [
        "刷新",
        "应用",
        "确定",
        "取消",
        "新建子组",
        "重命名",
        "删除组",
        "移至",
        "新建顶级组",
    ]
    .iter()
    .enumerate()
    {
        w.button(20 + i as u16, s);
    }
    for id in [30, 31] {
        w.add(id, "EDIT", "", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL as u32);
    }
    w.toolbar(
        50,
        &[
            "整组检查",
            "整组安装",
            "整组更新",
            "整组卸载",
            "开启自动更新",
            "关闭自动更新",
        ],
    );
    w.label(32, "组 ID / 目标路径");
    w.label(33, "显示名");
    w.label(34, "移动到顶层请输入 /。删除组不会卸载插件。");
    let (mut root, rev) = host.groups()?;
    let rows = host.list()?;
    root.populate(&rows);
    let tree = Tree::build(&w, &root, &rows, id);
    let mut ui = Screen {
        w,
        host,
        tree,
        root,
        rows,
        rev,
        selected: String::new(),
        fields: None,
        page: None,
        base: Value::Null,
        config_rev: 0,
    };
    ui.layout();
    unsafe {
        SetTimer(ui.w.hwnd, 43, 300, None);
    }
    ui.w.show();
    while let Some((id, code)) = ui.w.next() {
        match ui.event(id, code) {
            Ok(true) => break,
            Ok(false) => (),
            Err(e) => text(
                ui.w.get(if ui.page.is_some() { 420 } else { 4 }),
                &format!("操作失败：{e}"),
            ),
        }
    }
    page::position(&ui.w, host, "control", true);
    Ok(())
}
impl Screen<'_> {
    fn layout(&self) {
        let w = &self.w;
        let (width, height) = w.size();
        let x = (width / 3).clamp(185, 270);
        let span = width - x - 14;
        w.place(1, 12, 12, x - 24, height - 67);
        w.place(2, x, 15, span, 26);
        w.place(3, x, 42, span, 25);
        w.grid(&[10, 11, 12, 13, 14, 15], 6, [x, 74, span, 29], 4);
        w.place(4, x, height - 84, span, 30);
        w.place(20, 12, height - 43, 80, 29);
        for n in 1..=3 {
            w.place(20 + n, width - 280 + (n - 1) as i32 * 91, height - 43, 84, 29);
        }
        let group = self.selected.starts_with('/');
        for id in [24, 25, 26, 28, 30, 31, 32, 33, 34] {
            show(w, id, group);
        }
        show(w, 27, self.page.is_none());
        for id in 50..56 {
            show(w, id, group);
        }
        if group {
            w.grid(&[50, 51, 52, 53, 54, 55], 3, [x, 307, span, 28], 6);
        }
        if group {
            w.place(32, x, 129, 135, 26);
            w.place(30, x + 135, 125, span - 138, 26);
            w.place(33, x, 167, 135, 26);
            w.place(31, x + 135, 163, span - 138, 26);
            for n in 0..5 {
                w.place(24 + n, x + n as i32 * (span / 5), 210, span / 5 - 3, 30)
            }
            w.place(34, x, 257, span, 42)
        } else if let Some(p) = &self.page {
            p.layout(w, x, 113, span, height - 172);
        } else {
            show(w, 30, true);
            show(w, 32, true);
            w.place(32, x, height - 122, 134, 25);
            w.place(30, x + 135, height - 125, span - 222, 26);
            w.place(27, width - 95, height - 126, 80, 28);
            if let Some(f) = &self.fields {
                f.layout(w, x, 123, span)
            }
        }
        show(w, 4, self.page.is_none());
        enable(w.get(21), self.fields.is_some());
    }
    fn refresh(&mut self) -> Result<()> {
        (self.root, self.rev) = self.host.groups()?;
        self.rows = self.host.list()?;
        self.root.populate(&self.rows);
        self.tree = Tree::build(&self.w, &self.root, &self.rows, &self.selected);
        Ok(())
    }
    fn select(&mut self, i: usize) -> Result<()> {
        let Some(key) = self.tree.keys.get(i).cloned() else {
            return Ok(());
        };
        if let Some(f) = self.fields.take() {
            f.remove(&self.w)
        }
        if let Some(p) = self.page.take() {
            p.remove(&self.w)
        }
        self.selected = key;
        let id = &self.selected;
        let w = &self.w;
        for n in [4, 30, 31] {
            text(w.get(n), "")
        }
        if id.starts_with('/') {
            let g = self.root.find(id)?;
            text(w.get(2), &format!("{}   ·   {} 个插件", g.name, g.members().len()));
            text(w.get(3), id);
            text(w.get(31), &g.name);
        } else {
            text(w.get(2), &title(&self.rows, id));
            let row = lookup(&self.rows, id).unwrap_or(&Value::Null);
            let usage = row["pid"].as_u64().map(memory).unwrap_or_default();
            text(
                w.get(3),
                &format!(
                    "{}   {}   {}   {}",
                    id,
                    row["installed"]["version"].as_str().unwrap_or(""),
                    usage,
                    row["error"].as_str().unwrap_or("")
                ),
            );
            if id == "update" && row["state"] == "ready" {
                self.page = Some(Page::new(w, self.host)?);
            } else if row["installed"].is_object() {
                let view = self.host.view(id)?;
                if !view.settings.fields.is_empty() {
                    (self.base, self.config_rev) = self.host.config(id)?;
                    self.fields = Some(Fields::new(w, 100, view.settings, &self.base));
                }
            }
        }
        self.layout();
        Ok(())
    }
    fn apply(&mut self) -> Result<()> {
        if let Some(form) = &self.fields {
            let mut patch = form.patch(&self.w)?;
            patch.as_object_mut().unwrap().retain(|k, v| self.base[k] != *v);
            if patch.as_object().unwrap().is_empty() {
                return Ok(());
            }
            let result = self
                .host
                .patch(&self.selected, self.config_rev, patch.clone(), "commit");
            let result = match result {
                Err(e)
                    if e == "validation_required"
                        && confirm(self.w.hwnd, "插件尚未启动。暂存这些设置，下次启动时验证？") =>
                {
                    self.host
                        .patch(&self.selected, self.config_rev, patch.clone(), "stage")?
                }
                v => v?,
            };
            self.config_rev = result["saved"].as_u64().ok_or("revision")?;
            for (k, v) in patch.as_object().unwrap() {
                self.base[k] = v.clone()
            }
            text(
                self.w.get(4),
                if result["pending"] == true {
                    "已暂存，等待验证"
                } else {
                    "已应用"
                },
            );
        }
        Ok(())
    }
    fn event(&mut self, id: u16, code: isize) -> Result<bool> {
        match id {
            CLOSE | 23 => return Ok(true),
            RESIZE => self.layout(),
            1 => self.select(code as usize)?,
            39 => self.drop_at(code as usize)?,
            TIMER if code == 43 => {
                if let Some(key) = super::SELECT.lock().map_err(|_| "selection")?.take() {
                    if let Some(i) = self.tree.keys.iter().position(|k| k == &key) {
                        use windows_sys::Win32::UI::Controls::*;
                        unsafe {
                            SendMessageW(self.w.get(1), TVM_SELECTITEM, TVGN_CARET as usize, self.tree.items[i]);
                        }
                    }
                }
            }

            228..=291 if code == 0 => {
                if let Some(fields) = &self.fields {
                    fields.browse(&self.w, id)
                }
            }
            20 if code == 0 => {
                self.host.get("refresh", "")?;
                self.refresh()?;
            }
            21 | 22 if code == 0 => {
                self.apply()?;
                return Ok(id == 22);
            }
            10..=15 if code == 0 => self.lifecycle(id)?,
            24..=28 if code == 0 => self.group(id)?,
            50..=55 if code == 0 && self.selected.starts_with('/') => {
                self.packages(id)?;
            }
            _ => {
                if let Some(p) = &mut self.page {
                    p.event(&self.w, self.host, id, code)?
                }
            }
        }
        Ok(false)
    }
}
