use crate::{
    identity::{validate_groups, Groups},
    session::Result,
};
use serde_yaml_ng::{Mapping, Value};
use std::{
    fs,
    io::{self, Write},
    path::Path,
};

pub fn replace(path: &Path, bytes: &[u8]) -> Result<()> {
    let parent = path.parent().ok_or("data_path")?;
    fs::create_dir_all(parent).map_err(|_| "data_directory")?;
    let tmp = path.with_extension(format!("pending-{}", std::process::id()));
    let mut f = fs::File::create_new(&tmp).map_err(|_| "data_create")?;
    let written = f.write_all(bytes).and_then(|_| f.sync_all());
    drop(f);
    if written.and_then(|_| fs::rename(&tmp, path)).is_err() {
        let _ = fs::remove_file(tmp);
        return Err("data_replace");
    }
    Ok(())
}

fn key(rule: &Value) -> Result<String> {
    let path = rule["path"]
        .as_str()
        .filter(|p| !p.trim().is_empty() && !p.contains('|'))
        .ok_or("path")?;
    let mut key = path.to_lowercase();
    for field in ["guid", "class", "id"] {
        if let Some(v) = rule.get(field) {
            if field == "id" {
                if rule.get("class").is_none() {
                    return Err("class");
                }
                let n = v.as_u64().and_then(|v| u32::try_from(v).ok()).ok_or("id")?;
                key.push_str(&format!("|id:{n}"));
            } else {
                if field == "class" && rule.get("guid").is_some() {
                    return Err("ambiguous");
                }
                let s = v
                    .as_str()
                    .filter(|v| !v.is_empty() && !v.contains('|'))
                    .ok_or("selector")?;
                key.push_str(&format!("|{field}:{}", s.to_lowercase()));
            }
        }
    }
    Ok(key)
}

fn rule(key: &str) -> Result<Value> {
    let mut parts = key.split('|');
    let mut row = Mapping::new();
    row.insert("path".into(), parts.next().ok_or("path")?.into());
    for p in parts {
        let (k, v) = p.split_once(':').ok_or("selector")?;
        row.insert(
            k.into(),
            if k == "id" {
                v.parse::<u32>().map_err(|_| "id")?.into()
            } else {
                v.into()
            },
        );
    }
    Ok(Value::Mapping(row))
}

fn read(path: &Path) -> Result<String> {
    match fs::symlink_metadata(path) {
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(String::new()),
        Ok(meta) if meta.is_file() => fs::read_to_string(path).map_err(|_| "config_read"),
        _ => Err("config_read"),
    }
}

#[derive(Default)]
pub struct Config {
    source: String,
    doc: Mapping,
    pub groups: Groups,
    pub fold: bool,
}

impl Config {
    pub fn load(path: &Path) -> Result<Self> {
        Self::parse(read(path)?)
    }
    fn parse(source: String) -> Result<Self> {
        let mut doc: Mapping = if source.trim().is_empty() {
            Mapping::new()
        } else {
            serde_yaml_ng::from_str(&source).map_err(|_| "invalid_config")?
        };
        let fold = doc
            .entry("fold".into())
            .or_insert(false.into())
            .as_bool()
            .ok_or("fold")?;
        let mut groups = Groups::new();
        for (name, rows) in doc
            .entry("groups".into())
            .or_insert(Mapping::new().into())
            .as_mapping()
            .ok_or("groups")?
        {
            let name = name.as_str().ok_or("group_name")?;
            for row in rows.as_sequence().ok_or("rules")? {
                if groups.insert(key(row)?, name.to_owned()).is_some() {
                    return Err("duplicate_rule");
                }
            }
        }
        validate_groups(&groups)?;
        Ok(Self {
            source,
            doc,
            groups,
            fold,
        })
    }

    pub fn change(&self, key_str: &str, name: &str) -> Result<Mapping> {
        let mut doc = self.doc.clone();
        let groups = doc.get_mut("groups").and_then(Value::as_mapping_mut).ok_or("groups")?;
        let mut row = rule(key_str)?;
        if let Some(old) = self.groups.get(key_str) {
            if old == name {
                return Ok(doc);
            }
            let list = groups.get_mut(old).and_then(Value::as_sequence_mut).ok_or("rules")?;
            let i = list
                .iter()
                .position(|r| key(r).ok().as_deref() == Some(key_str))
                .ok_or("stale_icon")?;
            row = list.remove(i);
            if list.is_empty() {
                groups.shift_remove(old);
            }
        }
        if !name.is_empty() {
            groups
                .entry(name.into())
                .or_insert(Value::Sequence(vec![]))
                .as_sequence_mut()
                .ok_or("rules")?
                .push(row);
        }
        Ok(doc)
    }
    pub fn set_fold(&self, on: bool) -> Mapping {
        let mut doc = self.doc.clone();
        doc.insert("fold".into(), on.into());
        doc
    }
    pub fn commit(&mut self, path: &Path, doc: Mapping) -> Result<()> {
        if doc == self.doc && !self.source.is_empty() {
            return if read(path)? == self.source {
                Ok(())
            } else {
                Err("groups_changed")
            };
        }
        let mut text = serde_yaml_ng::to_string(&doc).map_err(|_| "groups_encode")?;
        // Preserve a hand-edited document byte for byte when only toggling fold.
        if self.doc.get("groups") == doc.get("groups") && self.source.lines().any(|s| s.starts_with("fold:")) {
            let mut updated = String::new();
            for line in self.source.split_inclusive('\n') {
                if line.starts_with("fold:") {
                    updated.push_str(if doc["fold"] == true {
                        "fold: true"
                    } else {
                        "fold: false"
                    });
                    if let Some((_, comment)) = line.split_once('#') {
                        updated.push_str(" #");
                        updated.push_str(comment);
                    } else {
                        updated.push('\n');
                    }
                } else {
                    updated.push_str(line);
                }
            }
            text = updated;
        } else {
            let mut comments = String::new();
            for line in self.source.lines() {
                // A hash inside a quoted path is part of the filename.
                let mut quote = None;
                let mut escaped = false;
                let mut space = true;
                for (i, c) in line.char_indices() {
                    if escaped {
                        escaped = false;
                        continue;
                    }
                    match c {
                        '\\' if quote == Some('"') => escaped = true,
                        '#' if quote.is_none() && space => {
                            comments.push_str(&line[i..]);
                            comments.push('\n');
                            break;
                        }
                        q if Some(q) == quote => quote = None,
                        '"' | '\'' if quote.is_none() && space => quote = Some(c),
                        _ => (),
                    }
                    space = c.is_whitespace();
                }
            }
            text.insert_str(0, &comments);
        }
        let next = Self::parse(text)?;
        if next.doc != doc || read(path)? != self.source {
            return Err("groups_changed");
        }
        replace(path, next.source.as_bytes())?;
        *self = next;
        Ok(())
    }
}

#[cfg(test)]
#[path = "../test/config.rs"]
mod tests;
