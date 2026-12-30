use crate::{desktop::Monitor, resources::Imports, Result};
use serde::{Deserialize, Serialize};
use std::{
    collections::BTreeMap,
    fs,
    io::{self, Write},
    path::{Component, Path, PathBuf},
};
use yaml_edit::{Document, Mapping};

#[derive(Clone, Copy, Debug, Default, Deserialize, Serialize, PartialEq)]
#[serde(rename_all = "lowercase")]
pub enum Mode {
    #[default]
    Keep,
    Center,
    Tile,
    Stretch,
    Fit,
    Fill,
}
impl Mode {
    pub const ALL: [Self; 6] = [
        Self::Keep,
        Self::Center,
        Self::Tile,
        Self::Stretch,
        Self::Fit,
        Self::Fill,
    ];
    pub fn position(self, current: i32) -> i32 {
        if self == Self::Keep {
            current
        } else {
            self as i32 - 1
        }
    }
}

#[derive(Clone, Default, Debug, Deserialize, Serialize, PartialEq)]
#[serde(default)]
pub struct Defaults {
    pub wallpaper_mode: Mode,
    pub apply_on_startup: bool,
}

#[derive(Clone, Default, Debug, Deserialize, Serialize, PartialEq)]
#[serde(default)]
pub struct Profile {
    pub name: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub wallpaper: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub rotation: Option<u32>,
}

#[derive(Clone, Default, Debug, Deserialize, Serialize, PartialEq)]
#[serde(default)]
pub struct Settings {
    pub defaults: Defaults,
    pub monitors: BTreeMap<String, Profile>,
}

impl Settings {
    pub fn selected(&self, m: &Monitor) -> Option<&str> {
        self.monitors.get(&m.device.key)?.wallpaper.as_deref()
    }
    pub fn rotation(&self, m: &Monitor) -> Option<u32> {
        self.monitors.get(&m.device.key)?.rotation
    }
    pub fn edit(&mut self, m: &Monitor) -> &mut Profile {
        self.monitors.entry(m.device.key.clone()).or_insert_with(|| Profile {
            name: m.device.name.clone(),
            ..Default::default()
        })
    }
    fn validate(&self) -> Result<()> {
        for (key, profile) in &self.monitors {
            if key.trim().is_empty() || profile.name.chars().any(char::is_control) {
                return Err("显示器标识或名称无效。");
            }
            if profile.rotation.is_some_and(|v| !matches!(v, 0 | 90 | 180 | 270)) {
                return Err("rotation 只支持 0、90、180、270。");
            }
            if let Some(file) = &profile.wallpaper {
                let path = Path::new(file);
                if file.trim().is_empty()
                    || file.chars().any(char::is_control)
                    || file.starts_with(['\\', '/'])
                    || path.components().any(|c| c == Component::ParentDir)
                    || (!path.is_absolute() && !path.starts_with("resources"))
                {
                    return Err("请选择本地图片或 resources 下的文件。");
                }
            }
        }
        Ok(())
    }
    fn parse(text: &str) -> Result<Self> {
        let doc: serde_yaml_ng::Value = serde_yaml_ng::from_str(text).map_err(|_| "config.yml 格式错误或键重复。")?;
        if ["rotation", "position", "by_resolution"]
            .iter()
            .any(|k| doc.get(*k).is_some())
        {
            return Err("请将旧配置转换为按屏幕分组的格式。");
        }
        let s: Self = serde_yaml_ng::from_value(doc).map_err(|_| "请检查 defaults 和 monitors 字段。")?;
        s.validate()?;
        Ok(s)
    }
}
fn read(path: &Path) -> Result<String> {
    match fs::symlink_metadata(path) {
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(String::new()),
        Ok(m) if m.is_file() && m.len() <= 65536 => fs::read_to_string(path).map_err(|_| "无法读取 config.yml。"),
        _ => Err("配置文件不可读或超过 64 KiB。"),
    }
}

pub struct Config {
    home: PathBuf,
    source: String,
    pub settings: Settings,
}

impl Config {
    pub fn load(home: &Path) -> Result<Self> {
        let source = read(&home.join("config.yml"))?;
        let settings = if source.is_empty() {
            Settings::default()
        } else {
            Settings::parse(&source)?
        };

        Ok(Self {
            home: home.into(),
            source,
            settings,
        })
    }
    pub fn resolve(&self, path: &str) -> Result<String> {
        if path.starts_with(['\\', '/']) {
            return Err("请选择本地图片。");
        }
        let full = self.home.join(path);
        let file = full.to_str().ok_or("图片路径无效。")?;
        Ok(file.strip_prefix(r"\\?\").unwrap_or(file).to_owned())
    }

    pub fn save(&mut self, next: &Settings) -> Result<()> {
        next.validate()?;
        let file = self.home.join("config.yml");
        let mut next = next.clone();
        let mut imports = Imports::new(&self.home);
        for profile in next.monitors.values_mut() {
            if let Some(file) = &mut profile.wallpaper {
                if Path::new(file).is_absolute() {
                    *file = imports.copy(file)?;
                }
            }
        }
        let text = self.render(&next)?;
        if text.len() > 65536 {
            return Err("配置超过 64 KiB。");
        }
        if read(&file)? != self.source {
            return Err("配置已变化，请重新读取。");
        }
        let tmp = file.with_extension(format!("{}.tmp", std::process::id()));
        let mut out = fs::File::create_new(&tmp).map_err(|_| "无法新建临时配置。")?;
        let result = out.write_all(text.as_bytes()).and_then(|_| out.sync_all());
        drop(out);
        if result.and_then(|_| fs::rename(&tmp, file)).is_err() {
            let _ = fs::remove_file(tmp);
            return Err("保存失败，原配置未变。");
        }
        self.source = text;
        imports.commit();
        self.settings = next;
        Ok(())
    }

    // Only touch the changed leaves. Typed parsing checks the result before we replace the file.
    fn render(&self, next: &Settings) -> Result<String> {
        let encode = || "无法安全更新配置，请检查 YAML。";
        if self.source.trim().is_empty() {
            return serde_yaml_ng::to_string(next).map_err(|_| encode());
        }
        let doc = self.source.parse::<Document>().map_err(|_| encode())?;
        let root = doc.as_mapping().ok_or_else(encode)?;
        let old = &self.settings;
        if old.defaults != next.defaults {
            let d = root.get_mapping("defaults").unwrap_or_default();
            if old.defaults.wallpaper_mode != next.defaults.wallpaper_mode {
                let mode = serde_yaml_ng::to_value(next.defaults.wallpaper_mode).map_err(|_| encode())?;
                d.set("wallpaper_mode", mode.as_str().ok_or_else(encode)?);
            }
            if old.defaults.apply_on_startup != next.defaults.apply_on_startup {
                d.set("apply_on_startup", next.defaults.apply_on_startup);
            }
            if root.get_mapping("defaults").is_none() {
                root.set("defaults", d);
            }
        }
        if old.monitors != next.monitors {
            let screens = root.get_mapping("monitors").unwrap_or_default();
            for (id, p) in &next.monitors {
                let before = old.monitors.get(id);
                if before == Some(p) {
                    continue;
                }
                let node = screens.get_mapping(id.as_str()).unwrap_or_else(Mapping::new);
                if before.map(|v| &v.name) != Some(&p.name) {
                    node.set("name", p.name.as_str());
                }
                if before.and_then(|v| v.wallpaper.as_ref()) != p.wallpaper.as_ref() {
                    node.set("wallpaper", p.wallpaper.as_deref());
                }
                if before.and_then(|v| v.rotation) != p.rotation {
                    node.set("rotation", p.rotation);
                }
                if before.is_none() {
                    screens.set(id.as_str(), node);
                }
            }
            if root.get_mapping("monitors").is_none() {
                root.set("monitors", screens);
            }
        }
        let text = doc.to_string();
        if Settings::parse(&text).as_ref() != Ok(next) {
            return Err(encode());
        }
        Ok(text)
    }
}

#[cfg(test)]
#[path = "../test/config.rs"]
mod tests;
