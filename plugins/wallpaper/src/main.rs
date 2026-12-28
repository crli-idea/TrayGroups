#![cfg_attr(not(test), windows_subsystem = "windows")]
mod desktop;
use desktop::{Desktop, Monitor};
use peer::{Result, Service};
use serde::Deserialize;
use serde_json::{json, Value};
use std::{collections::BTreeMap, path::Path};
use windows_sys::Win32::UI::HiDpi::*;

#[derive(Deserialize, Default)]
#[serde(default, deny_unknown_fields)]
struct Settings {
    monitors: BTreeMap<String, String>,
    by_resolution: BTreeMap<String, String>,
    position: Option<i32>,
}

impl Settings {
    fn image(&self, m: &Monitor) -> Option<&String> {
        let r = m.rect;
        let size = format!("{}x{}", r.right - r.left, r.bottom - r.top);
        self.monitors
            .get(&m.id)
            .or_else(|| self.by_resolution.get(&size))
    }
}

struct Wallpaper(Settings);
struct Change<'a> {
    monitor: &'a Monitor,
    image: String,
}

fn resolve(s: &str) -> Result<String> {
    let mut p = Path::new(s).to_path_buf();
    if p.is_relative() {
        p = std::env::current_exe()
            .map_err(|_| "location")?
            .parent()
            .ok_or("location")?
            .join(p);
    }
    if !p.is_file() {
        return Err("image_missing");
    }
    let path = p.to_str().ok_or("image_path")?;
    let path = path.strip_prefix(r"\\?\").unwrap_or(path);
    if !desktop::valid(path) {
        return Err("image_invalid");
    }
    Ok(path.to_owned())
}

fn apply(d: &Desktop, old: i32, position: i32, changes: &[Change]) -> Result<()> {
    if !changes.is_empty() && position == 5 {
        return Err("span_conflict");
    }
    if old != position && !d.set_position(position) {
        return Err("position_failed");
    }
    for (i, c) in changes.iter().enumerate() {
        if !d.set(&c.monitor.id, &c.image) {
            let mut ok = true;
            for prev in changes[..i].iter().rev() {
                ok &= d.set(&prev.monitor.id, &prev.monitor.image);
            }
            if old != position {
                ok &= d.set_position(old)
            }
            return Err(if ok {
                "set_failed"
            } else {
                "rollback_incomplete"
            });
        }
    }
    Ok(())
}

impl Service for Wallpaper {
    type Settings = Settings;
    fn validate(cfg: &Settings) -> Result<()> {
        if cfg.position.is_some_and(|n| !(0..=5).contains(&n)) {
            return Err("position");
        }
        for res in cfg.by_resolution.keys() {
            let (w, h) = res.split_once('x').ok_or("resolution")?;
            if [w, h].iter().any(|n| n.parse::<u32>().unwrap_or(0) == 0) {
                return Err("resolution");
            }
        }
        for (id, path) in cfg.monitors.iter().chain(&cfg.by_resolution) {
            if id.is_empty() || path.trim().is_empty() || path.contains('\0') {
                return Err("image_path");
            }
        }
        Ok(())
    }
    fn start(s: Settings) -> Result<Self> {
        Ok(Self(s))
    }
    fn call(&mut self, op: &str, _: &Value) -> Result<Value> {
        if !matches!(
            op,
            "wallpaper.list" | "wallpaper.preview" | "wallpaper.apply"
        ) {
            return Err("unknown_method");
        }
        let d = Desktop::open()?;
        let screens = d.monitors()?;
        let old = d.position()?;
        let position = self.0.position.unwrap_or(old);
        let mut changes = vec![];
        let mut items = vec![];
        for m in &screens {
            let r = m.rect;
            let selected = self.0.image(m);
            items.push(
                json!({"id":m.id,"left":r.left,"top":r.top,"width":r.right-r.left,
                "height":r.bottom-r.top,"current":m.image,"selected":selected}),
            );
            if let Some(s) = selected.filter(|_| op != "wallpaper.list") {
                changes.push(Change {
                    monitor: m,
                    image: resolve(s)?,
                });
            }
        }
        if op == "wallpaper.apply" {
            if changes.is_empty() && self.0.position.is_none() {
                return Err("no_match");
            }
            apply(&d, old, position, &changes)?;
        }
        Ok(
            json!({"monitors":items,"position":old,"target_position":position,
            "matched":items.iter().filter(|m| !m["selected"].is_null()).count(),"applied":op=="wallpaper.apply"}),
        )
    }
}
fn main() -> std::process::ExitCode {
    unsafe {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    peer::run::<Wallpaper>(env!("CARGO_PKG_NAME"), env!("CARGO_PKG_VERSION"))
}
#[cfg(test)]
mod tests {
    use super::*;
    use windows_sys::Win32::Foundation::RECT;
    #[test]
    fn selection() {
        let mut s = Settings::default();
        let mut m = Monitor {
            id: "display-a".into(),
            rect: RECT {
                right: 3840,
                bottom: 2160,
                ..Default::default()
            },
            image: String::new(),
        };
        s.by_resolution
            .insert("3840x2160".into(), "wide.jpg".into());
        s.by_resolution
            .insert("1080x1920".into(), "portrait.jpg".into());
        s.monitors.insert("display-b".into(), "override.jpg".into());
        assert_eq!(s.image(&m).unwrap(), "wide.jpg");
        m.id = "display-b".into();
        assert_eq!(s.image(&m).unwrap(), "override.jpg");
        m.id = "display-c".into();
        m.rect.right = 1080;
        m.rect.bottom = 1920;
        assert_eq!(s.image(&m).unwrap(), "portrait.jpg");
        m.rect.right = 1920;
        assert!(s.image(&m).is_none());
    }
}
