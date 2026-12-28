#![windows_subsystem = "windows"]
mod desk;
mod model;
use group_kit::{json, Host, Value};
use std::{process::ExitCode, sync::Mutex};

struct Control;
static REQUEST: Mutex<Option<String>> = Mutex::new(None);
static WINDOW: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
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
                use std::sync::atomic::Ordering;
                let key = p["select"].as_str().unwrap_or_default().to_owned();
                if WINDOW.swap(true, Ordering::AcqRel) {
                    *REQUEST.lock().map_err(|_| "selection")? = Some(key);
                } else {
                    std::thread::spawn(move || {
                        let instance = host.get("status", "control").ok().map(|v| v["instance"].clone());
                        desk::open(host.clone(), key);
                        if let Some(instance) = instance {
                            if host
                                .request(json!({"op":"idle","plugin":"control","params":{"instance":instance}}))
                                .is_ok()
                            {
                                return;
                            }
                        }
                        WINDOW.store(false, Ordering::Release);
                    });
                }
                Ok(json!({"opened":true}))
            }
            _ => Err("unsupported"),
        }
    }
}
fn main() -> ExitCode {
    if std::env::args().nth(1).as_deref() == Some("--managed") {
        return peer::run::<Control>("control", env!("CARGO_PKG_VERSION"));
    }
    // A direct launch goes through the same managed instance as the tray and CLI.
    if let Err(e) = Host::locate().and_then(|h| h.call("control", "control.open", json!({}))) {
        let msg: Vec<u16> = format!("无法打开插件管理：{e}\0").encode_utf16().collect();
        unsafe {
            windows_sys::Win32::UI::WindowsAndMessaging::MessageBoxW(
                std::ptr::null_mut(),
                msg.as_ptr(),
                windows_sys::core::w!("PlugHelm"),
                16,
            );
        }
        return ExitCode::FAILURE;
    }
    ExitCode::SUCCESS
}
