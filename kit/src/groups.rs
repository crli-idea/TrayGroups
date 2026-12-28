use super::{json, Host, Result, Value};
use serde::{Deserialize, Serialize};
use std::{collections::HashSet, fs, path::Path};

#[derive(Clone, Default, Serialize, Deserialize, Debug)]
#[serde(deny_unknown_fields)]
pub struct Group {
    pub id: String,
    pub name: String,
    #[serde(default)]
    pub groups: Vec<Group>,
    #[serde(default)]
    pub plugins: Vec<String>,
}
pub fn valid(id: &str) -> bool {
    id.len() <= 64
        && id.starts_with(|c: char| c.is_ascii_lowercase())
        && id
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b"._-".contains(&b))
}
pub fn defaults(dir: &Path) -> Result<Vec<Group>> {
    let mut paths = Vec::new();
    if !dir.exists() {
        return Ok(Vec::new());
    }
    for item in fs::read_dir(dir).map_err(|e| e.to_string())? {
        let path = item.map_err(|e| e.to_string())?.path().join("collection.yml");
        if path.is_file() {
            paths.push(path)
        }
    }
    paths.sort();
    paths
        .into_iter()
        .map(|p| {
            let t = fs::read_to_string(&p).map_err(|e| e.to_string())?;
            if t.len() > 65536 {
                return Err("collection_too_large".into());
            }
            let g: Group = serde_yaml_ng::from_str(&t).map_err(|e| format!("{}: {e}", p.display()))?;
            if p.parent().and_then(Path::file_name) != Some(g.id.as_ref()) {
                return Err("collection_id_mismatch".into());
            }
            Ok(g)
        })
        .collect()
}
impl Group {
    pub fn check(&self) -> Result<()> {
        fn visit<'a>(g: &'a Group, level: usize, seen: &mut HashSet<&'a str>) -> Result<()> {
            if level > 16 {
                return Err("group_depth".into());
            }
            let mut local = HashSet::new();
            for c in &g.groups {
                if !valid(&c.id)
                    || !local.insert(&c.id)
                    || c.name.trim().is_empty()
                    || c.name.len() > 128
                    || c.name.chars().any(char::is_control)
                {
                    return Err(format!("invalid_group: {}", c.id));
                }
                visit(c, level + 1, seen)?;
            }
            for id in &g.plugins {
                if !valid(id) || !seen.insert(id) {
                    return Err(format!("invalid_or_duplicate_plugin: {id}"));
                }
            }
            Ok(())
        }
        visit(self, 0, &mut HashSet::new())
    }
    pub fn find(&self, path: &str) -> Result<&Self> {
        path.split('/').filter(|id| !id.is_empty()).try_fold(self, |g, id| {
            g.groups
                .iter()
                .find(|v| v.id == id)
                .ok_or_else(|| format!("unknown_group: {id}"))
        })
    }
    fn target(&mut self, path: &str) -> Result<&mut Self> {
        path.split('/').filter(|id| !id.is_empty()).try_fold(self, |g, id| {
            g.groups
                .iter_mut()
                .find(|v| v.id == id)
                .ok_or_else(|| format!("unknown_group: {id}"))
        })
    }
    pub fn members(&self) -> Vec<String> {
        let mut list = self.plugins.clone();
        for g in &self.groups {
            list.extend(g.members())
        }
        list
    }
    fn detach(&mut self, id: &str) {
        self.plugins.retain(|p| p != id);
        for g in &mut self.groups {
            g.detach(id)
        }
    }
    pub fn edit(&mut self, op: &str, path: &str, arg: &str, pos: usize) -> Result<()> {
        // All edits are made on a draft; never persist a partial move.
        let mut draft = self.clone();
        let (parent, id) = path.rsplit_once('/').unwrap_or(("", path));
        if path.is_empty() || !valid(id) || path.starts_with('/') || path.contains("//") {
            return Err("invalid_path".into());
        }
        match op {
            "create" => draft.target(parent)?.groups.push(Group {
                id: id.into(),
                name: arg.into(),
                ..Default::default()
            }),
            "rename" => draft.target(path)?.name = arg.into(),
            "assign" => {
                draft.detach(path);
                if !arg.is_empty() {
                    let dest = &mut draft.target(arg)?.plugins;
                    dest.insert(pos.min(dest.len()), path.into())
                }
            }
            "move" | "delete" => {
                if op == "move" && (arg == path || arg.starts_with(&format!("{path}/"))) {
                    return Err("cycle".into());
                }
                let from = draft.target(parent)?;
                let n = from.groups.iter().position(|g| g.id == id).ok_or("missing_group")?;
                let child = from.groups.remove(n);
                if op == "move" {
                    let dest = &mut draft.target(arg)?.groups;
                    dest.insert(pos.min(dest.len()), child)
                } else {
                    from.groups.splice(n..n, child.groups);
                    if !parent.is_empty() {
                        from.plugins.extend(child.plugins)
                    }
                }
            }
            _ => return Err("invalid_edit".into()),
        }
        draft.check()?;
        *self = draft;
        Ok(())
    }
    pub fn populate(&mut self, rows: &[Value]) {
        let known = self.members();
        self.plugins = rows
            .iter()
            .filter_map(|r| r["id"].as_str())
            .filter(|id| !known.iter().any(|s| s == id))
            .map(str::to_owned)
            .collect();
    }
    pub fn save(&self, host: &Host, rev: u64) -> Result<Value> {
        self.check()?;
        host.request(json!({"op":"commit","plugin":"control","revision":rev,"patch":{"groups":self.groups}}))
    }
}

#[test]
fn nesting() {
    let mut g = Group::default();
    g.edit("create", "a", "A", 0).unwrap();
    g.edit("create", "a/b", "B", 0).unwrap();
    g.edit("assign", "demo", "a/b", 0).unwrap();
    assert!(g.edit("move", "a", "a/b", 0).is_err());
    assert_eq!(g.members(), ["demo"]);
    g.edit("delete", "a", "", 0).unwrap();
    assert_eq!(g.find("b").unwrap().members(), ["demo"]);
    g.edit("assign", "demo", "", 0).unwrap();
    assert!(g.members().is_empty());
}
