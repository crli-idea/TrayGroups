use crate::{schedule, Result};
use serde::{Deserialize, Serialize};
use std::{
    fs,
    io::{self, Write},
    path::{Component, Path, PathBuf},
};
use windows_sys::Win32::Foundation::SYSTEMTIME;

#[derive(Clone, Debug, PartialEq, Deserialize, Serialize)]
#[serde(default, deny_unknown_fields)]
pub struct Settings {
    pub enabled: bool,
    pub interval_minutes: u32,
    pub output_directory: String,
    pub file_name_format: String,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            enabled: true,
            interval_minutes: 10,
            output_directory: "Captures".into(),
            file_name_format: "HH-mm".into(),
        }
    }
}

impl Settings {
    pub fn validate(&self, time: &SYSTEMTIME) -> Result<()> {
        if !(1..=1440).contains(&self.interval_minutes) {
            return Err("间隔必须是 1 到 1440 的整数。");
        }
        let dir = self.output_directory.as_str();
        let path = Path::new(dir);
        if dir.trim().is_empty()
            || dir.starts_with(['/', '\\'])
            || dir.contains(['<', '>', '"', '|', '?', '*'])
            || dir.chars().any(char::is_control)
            || dir
                .char_indices()
                .any(|(i, c)| c == ':' && (i != 1 || !path.is_absolute()))
            || path.components().any(|c| matches!(c, Component::ParentDir))
            || (!path.is_absolute()
                && matches!(path.components().find(|p| *p != Component::CurDir),Some(Component::Normal(p)) if p.eq_ignore_ascii_case("app")))
        {
            return Err("请填写本地文件夹路径，不要使用上级目录或程序包目录。");
        }
        schedule::format(&self.file_name_format, time)?;
        Ok(())
    }
}

pub struct Config {
    home: PathBuf,
    source: Option<String>,
    pub settings: Settings,
}

fn read(path: &Path) -> Result<Option<String>> {
    match fs::symlink_metadata(path) {
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(None),
        Ok(meta) if meta.is_file() && meta.len() <= 65536 => {
            fs::read_to_string(path).map(Some).map_err(|_| "无法读取配置。")
        }
        _ => Err("无法读取配置。"),
    }
}

impl Config {
    pub fn load(home: PathBuf) -> Result<Self> {
        let source = read(&home.join("config.yml"))?;
        let settings: Settings = match &source {
            None => Settings::default(),
            Some(doc) => serde_yaml_ng::from_str(doc).map_err(|_| "配置文件格式不正确。")?,
        };
        settings.validate(&crate::now())?;
        Ok(Self { home, source, settings })
    }
    pub fn directory(&self) -> PathBuf {
        self.home.join(&self.settings.output_directory)
    }
    pub fn reload(&mut self) -> Result<()> {
        *self = Self::load(self.home.clone())?;
        Ok(())
    }
    pub fn save(&mut self, next: Settings) -> Result<()> {
        next.validate(&crate::now())?;
        let file = self.home.join("config.yml");
        if read(&file)? != self.source {
            return Err("文件已被修改，请先重新读取配置。");
        }
        let text = serde_yaml_ng::to_string(&next).map_err(|_| "无法生成配置。")?;
        let tmp = file.with_extension(format!("{}.tmp", std::process::id()));
        let mut out = fs::File::create_new(&tmp).map_err(|_| "无法创建临时配置。")?;
        let result = out.write_all(text.as_bytes()).and_then(|_| out.sync_all());
        drop(out);
        if result.and_then(|_| fs::rename(&tmp, file)).is_err() {
            let _ = fs::remove_file(tmp);
            return Err("无法保存配置。");
        }
        self.settings = next;
        self.source = Some(text);
        Ok(())
    }
}

#[cfg(test)]
#[path = "../test/settings.rs"]
mod tests;
