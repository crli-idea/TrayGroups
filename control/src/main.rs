#![windows_subsystem = "windows"]
mod screen;
mod tree;
use group_kit::{json, ui::windows::*, Host, Value};
use std::{
    process::ExitCode,
    sync::atomic::{AtomicBool, Ordering},
};
struct Control;
static OPEN: AtomicBool = AtomicBool::new(false);
static SELECT: std::sync::Mutex<Option<String>> = std::sync::Mutex::new(None);
impl peer::Service for Control {
    type Settings = Value;
    fn validate(settings: &Value) -> peer::Result<()> {
        let root = group_kit::Group {
            groups: serde_json::from_value(settings["groups"].clone()).map_err(|_| "invalid_groups")?,
            ..Default::default()
        };
        root.check().map_err(|_| "invalid_groups")
    }
    fn start(_: Value) -> peer::Result<Self> {
        Ok(Self)
    }
    fn call(&mut self, method: &str, p: &Value) -> peer::Result<Value> {
        let host = Host::locate().map_err(|_| "root")?;
        match method {
            "control.tree" => Ok(json!(host.groups().map_err(|_| "groups")?.0)),
            "control.open" => {
                let selection = p["select"].as_str().unwrap_or("").to_owned();
                if !OPEN.swap(true, Ordering::AcqRel) {
                    std::thread::spawn(move || {
                        open(&host, &selection);
                        OPEN.store(false, Ordering::Release);
                        if let Ok(status) = host.get("status", "control") {
                            let _ = host.request(
                                json!({"op":"idle","plugin":"control","params":{"instance":status["instance"]}}),
                            );
                        }
                    });
                } else {
                    if !selection.is_empty() {
                        *SELECT.lock().map_err(|_| "selection")? = Some(selection);
                    }
                    tree::focus("PlugHelm · 插件管理");
                }
                Ok(json!({"opened":true}))
            }
            _ => Err("unsupported"),
        }
    }
}
fn open(host: &Host, id: &str) {
    if !tree::focus("PlugHelm · 插件管理") {
        if let Err(e) = screen::run(host, id) {
            notify(std::ptr::null_mut(), &e)
        }
    }
}
fn main() -> ExitCode {
    if std::env::args().nth(1).as_deref() == Some("--managed") {
        return peer::run::<Control>("control", env!("CARGO_PKG_VERSION"));
    }
    if let Ok(host) = Host::locate() {
        open(&host, "");
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    }
}
