use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

#[derive(Clone, Default, Debug, Deserialize, Serialize, PartialEq, Eq)]
pub struct Identity {
    pub pid: u32,
    pub started: u64,
    pub window: usize,
    pub id: u32,
    pub callback: u32,
    pub path: String,
    pub class: String,
    pub guid: Option<String>,
}

impl Identity {
    pub fn keys(&self) -> Vec<String> {
        let mut keys = vec![self.path.clone()];
        if let Some(guid) = &self.guid {
            keys.push(format!("{}|guid:{guid}", self.path));
        } else {
            let class = self.class.replace('%', "%25").replace('|', "%7c");
            keys.push(format!("{}|class:{class}", self.path));
            keys.push(format!("{}|class:{class}|id:{}", self.path, self.id));
        }
        keys
    }
}

#[derive(Clone, Deserialize, Serialize)]
#[serde(default, deny_unknown_fields)]
pub struct Settings {
    pub fold: bool,
    pub interval_seconds: u32,
}
impl Default for Settings {
    fn default() -> Self {
        Self {
            fold: true,
            interval_seconds: 15,
        }
    }
}

impl Settings {
    pub fn validate(&self) -> Result<(), &'static str> {
        if !(3..=300).contains(&self.interval_seconds) {
            return Err("interval_seconds");
        }
        Ok(())
    }
}

pub type Groups = BTreeMap<String, String>;

pub fn validate_groups(groups: &Groups) -> Result<(), &'static str> {
    if groups.len() > 512
        || groups.iter().any(|(key, name)| {
            key.trim().is_empty()
                || key.contains(['\n', '\r', '\0'])
                || name.trim().is_empty()
                || name.chars().count() > 48
                || name.chars().any(char::is_control)
        })
    {
        return Err("groups");
    }
    Ok(())
}

#[derive(Debug, Default, Serialize)]
pub struct Match {
    pub key: Option<String>,
    pub group: Option<String>,
    pub conflict: bool,
}

// Count every candidate before resolving any rule. A broad rule must never
// silently start folding a second icon when its process adds another one.
pub fn resolve<'a>(icons: impl Iterator<Item = &'a Identity>, groups: &Groups) -> Vec<Match> {
    let candidates: Vec<_> = icons.map(Identity::keys).collect();
    let mut counts = BTreeMap::new();
    for key in candidates.iter().flatten() {
        *counts.entry(key).or_insert(0) += 1;
    }
    candidates
        .iter()
        .map(|keys| {
            let selected = keys.iter().rev().find(|k| groups.contains_key(*k));
            let unique = keys.iter().find(|k| counts[*k] == 1);
            let conflict = selected.is_some_and(|k| counts[k] != 1);
            Match {
                key: selected.filter(|_| !conflict).or(unique).cloned(),
                group: selected.filter(|_| !conflict).map(|k| groups[k].clone()),
                conflict,
            }
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn collision_never_folds_both() {
        let a = Identity {
            path: "app.exe".into(),
            class: "notify".into(),
            ..Default::default()
        };
        let b = Identity { id: 2, ..a.clone() };
        let mut s = Groups::new();
        s.insert(a.path.clone(), "hidden".into());
        assert_eq!(resolve([&a].into_iter(), &s)[0].group.as_deref(), Some("hidden"));
        let rows = resolve([&a, &b].into_iter(), &s);
        assert!(rows.iter().all(|m| m.conflict && m.group.is_none()));
        assert_ne!(rows[0].key, rows[1].key);
        s.insert(rows[1].key.clone().unwrap(), "tools".into());
        let rows = resolve([&a, &b].into_iter(), &s);
        assert!(rows[0].group.is_none());
        assert_eq!(rows[1].group.as_deref(), Some("tools"));
        assert!(resolve([&a, &a].into_iter(), &s)[0].key.is_none());
    }
}
