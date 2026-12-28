//! Read-only projection. A group path and a plugin ID are different namespaces.
use group_kit::{ops::lookup, ui, Group, Host, Result, Value};

#[derive(Clone)]
pub struct Entry {
    pub id: String,
    pub name: String,
    pub version: String,
    pub state: &'static str,
    pub pid: String,
    pub group: String,
    pub mode: &'static str,
    pub enabled: bool,
    pub ready: bool,
    pub installed: bool,
}
impl Entry {
    pub fn matches(&self, query: &str) -> bool {
        [&self.id, &self.name, &self.group, &self.pid]
            .iter()
            .any(|v| v.to_lowercase().contains(query))
    }
    fn new(rows: &[Value], id: &str, path: &str) -> Self {
        let r = lookup(rows, id).unwrap_or(&Value::Null);
        let meta = &r["installed"];
        let installed = meta.is_object();
        let enabled = r["enabled"] == true;
        let once = meta["mode"] == "once";
        let ready = installed && enabled && !once && r["state"] == "ready";
        let state = if !installed {
            "未安装"
        } else if !enabled {
            "已禁用"
        } else if ready {
            "运行中"
        } else if r["error"].is_string() {
            "异常"
        } else if once {
            "按需"
        } else {
            "已停止"
        };
        let mode = match meta["mode"].as_str() {
            Some("resident") => "常驻",
            Some("demand") => "按需",
            Some("once") => "一次性",
            Some("event") => "事件触发",
            _ => "—",
        };
        let pid = r["pid"]
            .as_u64()
            .filter(|_| ready)
            .map_or("—".into(), |n| n.to_string());
        Self {
            id: id.into(),
            name: meta["name"].as_str().unwrap_or(id).into(),
            version: meta["version"].as_str().unwrap_or("—").into(),
            state,
            pid,
            mode,
            enabled,
            ready,
            installed,
            group: path.into(),
        }
    }
    pub fn actions(&self) -> Vec<(&'static str, &'static str)> {
        if !self.installed || self.id == "control" {
            return vec![];
        }
        if !self.enabled {
            return vec![("enable", "启用")];
        }
        let mut ops = vec![("disable", "禁用")];
        if self.ready {
            ops.extend([("stop", "停止"), ("restart", "重启"), ("reload", "重载配置")])
        } else if self.mode != "一次性" {
            ops.push(("start", "启动"))
        }
        ops
    }
}
#[derive(Default)]
pub struct Catalog {
    pub root: Group,
    pub rev: u64,
    pub rows: Vec<Value>,
    pub entries: Vec<Entry>,
    pub paths: Vec<(String, String, usize)>,
}
impl Catalog {
    pub fn load(host: &Host) -> Result<Self> {
        let (mut root, rev) = host.groups()?;
        let rows = host.list()?;
        root.populate(&rows);
        let mut data = Self {
            rows,
            rev,
            ..Default::default()
        };
        data.walk(&root, "", 0);
        data.root = root;
        Ok(data)
    }
    fn walk(&mut self, g: &Group, path: &str, depth: usize) {
        for sub in &g.groups {
            let key = format!("{path}/{}", sub.id);
            self.paths.push((key.clone(), sub.name.clone(), depth));
            self.walk(sub, &key, depth + 1)
        }
        for id in &g.plugins {
            self.entries.push(Entry::new(&self.rows, id, path));
        }
    }
    pub fn find(&self, id: &str) -> Option<&Entry> {
        self.entries.iter().find(|e| e.id == id)
    }
    pub fn group(&self, path: &str) -> String {
        self.paths
            .iter()
            .find(|p| p.0 == path)
            .map(|p| p.1.clone())
            .unwrap_or_else(|| "未分组".into())
    }
    pub fn commands(&self, id: &str, menu: &ui::Menu) -> Vec<(String, String)> {
        let Some(row) = lookup(&self.rows, id) else {
            return vec![];
        };
        let mut result = vec![];
        let mut add = |cmd: &str, label: &str| {
            if row["installed"]["commands"].get(cmd).is_some()
                && !result.iter().any(|(c, _): &(String, String)| c == cmd)
            {
                result.push((cmd.into(), label.into()));
            }
        };
        if let Some(cmd) = &menu.default {
            add(cmd, "打开")
        }
        for item in &menu.items {
            if let ui::Item::Command { command, label } = item {
                add(command, label)
            }
        }
        result
    }
}
#[test]
fn separate_group_and_plugin() {
    let mut data = Catalog {
        rows: vec![
            group_kit::json!({"id":"network","enabled":true,"state":"ready","pid":77,"installed":{"mode":"once","commands":{"network.open":1}}}),
        ],
        ..Default::default()
    };
    let mut g = Group::default();
    g.edit("create", "network", "连接", 0).unwrap();
    g.edit("assign", "network", "network", 0).unwrap();
    data.walk(&g, "", 0);
    let item = data.find("network").unwrap();
    assert_eq!(data.group(&item.group), "连接");
    assert_eq!(item.state, "按需");
    assert!(!item.matches("77"));
    let view = ui::View::parse("menu: {default: network.open, items: [{command: bad, label: x}]}").unwrap();
    assert_eq!(data.commands("network", &view.menu).len(), 1)
}
