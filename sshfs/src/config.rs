use crate::Result;
use serde::Deserialize;
use std::{
    fs,
    io::{self, Write},
    path::{Path, PathBuf},
};

#[derive(Debug, PartialEq, Clone, Copy, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub auto_repair: bool,
    pub interval_seconds: u64,
    pub failure_threshold: u8,
}
impl Default for Settings {
    fn default() -> Self {
        Self {
            auto_repair: false,
            interval_seconds: 60,
            failure_threshold: 3,
        }
    }
}
impl Settings {
    fn validate(self) -> Result<Self> {
        if !(5..=3600).contains(&self.interval_seconds) {
            return Err("检测间隔须为 5–3600 秒。");
        }
        if !(2..=10).contains(&self.failure_threshold) {
            return Err("连续失败次数须为 2–10。");
        }
        Ok(self)
    }
    // Only edit flat scalar keys; refuse to rewrite unfamiliar YAML layouts.
    fn patch(self, source: &str) -> Result<String> {
        let mut text = source.to_owned();
        if !text.is_empty() && !text.ends_with('\n') {
            text.push('\n')
        }
        for (name, value) in [
            ("auto_repair", self.auto_repair.to_string()),
            ("interval_seconds", self.interval_seconds.to_string()),
            ("failure_threshold", self.failure_threshold.to_string()),
        ] {
            let key = format!("{name}:");
            if let Some(line) = text.lines().find(|s| s.starts_with(&key)) {
                let note = line.split_once('#').map_or(String::new(), |(_, s)| format!("  #{s}"));
                let start = line.as_ptr() as usize - text.as_ptr() as usize;
                text.replace_range(start..start + line.len(), &format!("{key} {value}{note}"));
            } else {
                text.push_str(&format!("{key} {value}\n"))
            }
        }
        if text.len() > 65536 || serde_yaml_ng::from_str::<Settings>(&text).ok() != Some(self) {
            return Err("配置布局无法安全修改。");
        }
        Ok(text)
    }
}
pub struct Config {
    pub home: PathBuf,
    pub settings: Settings,
    source: Option<String>,
}
fn read(path: &Path) -> Result<Option<String>> {
    match fs::symlink_metadata(path) {
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(None),
        Ok(m) if m.is_file() && m.len() <= 65536 => fs::read_to_string(path).map(Some).map_err(|_| "读取配置失败。"),
        _ => Err("配置文件无效。"),
    }
}
impl Config {
    pub fn load(home: PathBuf) -> Result<Self> {
        let source = read(&home.join("config.yml"))?;
        let settings = match &source {
            None => Settings::default(),
            Some(text) => serde_yaml_ng::from_str(text).map_err(|_| "请检查 config.yml。")?,
        };
        Ok(Self {
            home,
            source,
            settings: settings.validate()?,
        })
    }
    pub fn save(&mut self, settings: Settings) -> Result<()> {
        let text = settings.validate()?.patch(self.source.as_deref().unwrap_or(""))?;
        let file = self.home.join("config.yml");
        if read(&file)? != self.source {
            return Err("文件已修改，请重新加载配置。");
        }
        let tmp = file.with_extension(format!("{}.tmp", std::process::id()));
        let mut out = fs::File::create_new(&tmp).map_err(|_| "无法创建临时配置。")?;
        let result = out.write_all(text.as_bytes()).and_then(|_| out.sync_all());
        drop(out);
        if result.and_then(|_| fs::rename(&tmp, &file)).is_err() {
            let _ = fs::remove_file(tmp);
            return Err("保存配置失败。");
        }
        self.settings = settings;
        self.source = Some(text);
        Ok(())
    }
}
