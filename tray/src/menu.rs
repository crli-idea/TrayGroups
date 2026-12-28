use group_kit::{
    json,
    ops::lookup,
    ui::{self, windows::menu::Popup, Item},
    Group, Host, Result, Value,
};
use windows_sys::Win32::UI::WindowsAndMessaging::*;
const FIRST: usize = 20000;
pub struct Actions {
    host: Host,
    rows: Vec<Value>,
    allowed: Value,
    calls: Vec<(String, String, Value)>,
}
impl Actions {
    pub fn load() -> Result<(Self, Group)> {
        let host = Host::locate()?;
        let rows = host.list()?;
        let allowed = host.get("config", "tray")?["node"]["access"]["allow"]["call"].take();
        let (mut groups, _) = host.groups()?;
        groups.populate(&rows);
        Ok((
            Self {
                host,
                rows,
                allowed,
                calls: Vec::new(),
            },
            groups,
        ))
    }
    fn add(&mut self, m: &Popup, label: &str, id: &str, command: &str, params: Value) {
        let target = format!("{id}/{command}");
        let granted = self
            .allowed
            .as_array()
            .is_some_and(|a| a.iter().any(|v| v == "*" || v == &target));
        let ok = granted
            && lookup(&self.rows, id).is_some_and(|r| {
                r["enabled"] == true
                    && r["installed"]["commands"][command] == 1
                    && (r["state"] == "ready" || r["installed"]["mode"] != "resident")
            });
        if self.calls.len() >= 4000 {
            return;
        }
        m.add(label, FIRST + self.calls.len(), ok);
        self.calls.push((id.into(), command.into(), params));
    }
    fn settings(&mut self, m: &Popup, label: &str, target: &str) {
        self.add(m, label, "control", "control.open", json!({"select":target}));
    }
    fn plugin(&mut self, m: &Popup, id: &str) {
        let Some(r) = lookup(&self.rows, id) else { return };
        let label = r["installed"]["name"].as_str().unwrap_or(id).to_string();
        let Ok(view) = self.host.view(id) else {
            self.settings(m, &label, id);
            return;
        };
        if view.menu.visible == Some(false) {
            return;
        }
        if !view.menu.items.is_empty() {
            let sub = Popup::new();
            for item in view.menu.items {
                match item {
                    Item::Separator { separator: true } => sub.separator(),
                    Item::Command { label, command } => self.add(&sub, &label, id, &command, json!({})),
                    Item::Action { label, action } if action == "settings" => self.settings(&sub, &label, id),
                    _ => {}
                }
            }
            m.sub(&label, sub)
        } else if let Some(command) = view.menu.default {
            self.add(m, &label, id, &command, json!({}));
        } else {
            self.settings(m, &label, id)
        }
    }
    fn group(&mut self, parent: &Popup, g: &Group, path: &str) {
        let p = if path.is_empty() {
            g.id.clone()
        } else {
            format!("{path}/{}", g.id)
        };
        let personal = self.host.0.join("data/tray/collections").join(&p);
        let options = group_kit::view(&if personal.join("ui.yml").is_file() {
            personal
        } else {
            self.host.0.join("collections").join(&p)
        })
        .unwrap_or_default()
        .menu;
        if options.visible == Some(false) {
            return;
        }
        let m = Popup::new();
        let mut done = std::collections::HashSet::new();
        for item in options.items {
            match item {
                Item::Separator { separator: true } => m.separator(),
                Item::Action { action, label } if action == "group.settings" => {
                    self.settings(&m, &label, &format!("/{p}"))
                }
                Item::Group { group } => {
                    if let Some(c) = g
                        .groups
                        .iter()
                        .find(|c| c.id == group && done.insert((true, c.id.clone())))
                    {
                        self.group(&m, c, &p)
                    }
                }
                Item::Plugin { plugin } if g.plugins.contains(&plugin) && done.insert((false, plugin.clone())) => {
                    self.plugin(&m, &plugin)
                }
                _ => (),
            }
        }
        for c in &g.groups {
            if !done.contains(&(true, c.id.clone())) {
                self.group(&m, c, &p)
            }
        }
        for id in &g.plugins {
            if !done.contains(&(false, id.clone())) {
                self.plugin(&m, id)
            }
        }
        if unsafe { GetMenuItemCount(m.0) } > 0 {
            parent.sub(&g.name, m)
        }
    }
    pub fn fill(&mut self, m: &Popup, root: &Group) {
        for g in &root.groups {
            self.group(m, g, "")
        }
        for id in &root.plugins {
            self.plugin(m, id)
        }
        if unsafe { GetMenuItemCount(m.0) } > 0 {
            m.separator()
        }
    }
    pub fn invoke(&self, n: usize) -> bool {
        let Some((id, command, params)) = n.checked_sub(FIRST).and_then(|i| self.calls.get(i)) else {
            return false;
        };
        let (host, id, command, params) = (self.host.clone(), id.clone(), command.clone(), params.clone());
        std::thread::spawn(move || {
            let result = if id.is_empty() {
                host.get("exit", "")
            } else {
                host.call(&id, &command, params)
            };
            if let Err(e) = result {
                ui::windows::notify(std::ptr::null_mut(), &format!("{id} · {command}: {e}"))
            }
        });
        true
    }
    pub fn exit(&mut self, m: &Popup) {
        m.add("退出 PlugHelm", FIRST + self.calls.len(), true);
        self.calls.push((String::new(), "exit".into(), json!({})))
    }
}

#[cfg(test)]
#[path = "../test/menu.rs"]
mod tests;
