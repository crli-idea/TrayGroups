#![windows_subsystem = "windows"]
mod screen;
use screen::{focus, open};
mod source;
mod swap;
use group_kit::{groups::valid, json, Host, Result, Value};
use std::{
    collections::BTreeMap,
    fs,
    io::Write,
    process::ExitCode,
    sync::{
        atomic::{AtomicBool, Ordering},
        Arc, Mutex,
    },
    time::{Duration, Instant},
};

#[derive(Default)]
struct Progress {
    busy: bool,
    percent: usize,
    message: String,
    results: BTreeMap<String, Value>,
}
struct Update {
    host: Host,
    cfg: Value,
    progress: Arc<Mutex<Progress>>,
    wake: Instant,
}
static WINDOW: AtomicBool = AtomicBool::new(false);
fn log(host: &Host, s: &str) {
    let dir = swap::data(host);
    if fs::create_dir_all(&dir).is_ok() {
        let path = dir.join("history.log");
        if fs::metadata(&path).is_ok_and(|m| m.len() > 262144) {
            let _ = fs::rename(&path, dir.join("history.old"));
        }
        if let Ok(mut f) = fs::OpenOptions::new().append(true).create(true).open(path) {
            let _ = writeln!(
                f,
                "{}  {s}\r",
                std::time::SystemTime::now()
                    .duration_since(std::time::UNIX_EPOCH)
                    .unwrap_or_default()
                    .as_secs()
            );
        }
    }
}
fn current(host: &Host, id: &str) -> Result<Option<String>> {
    let version = if id == "manager" {
        host.get("info", "")?["version"].clone()
    } else {
        host.get("status", id)?["installed"]["version"].clone()
    };
    Ok(version.as_str().map(str::to_owned))
}
fn process(host: &Host, cfg: &Value, id: &str, op: &str) -> Result<Value> {
    let policy = source::policy(cfg, id);
    let mut result = json!({});
    let mut index = Value::Null;
    let manual = op != "auto";
    let enabled = policy["auto_update"].as_bool().unwrap_or(false);
    if !matches!(op, "remove" | "rollback") {
        index = source::index(policy, id)?;
        result["latest"] = index["version"].clone();
        if let Some(v) = current(host, id)? {
            if source::version(&v)? >= source::version(index["version"].as_str().ok_or("version")?)? {
                result["message"] = json!("已是最新");
                return Ok(result);
            }
        } else if op != "install" {
            result["message"] = json!("未安装");
            return Ok(result);
        }
        if op == "check" || (!manual && !enabled) {
            result["message"] = json!("可更新");
            result["upgrade_available"] = json!(true);
            return Ok(result);
        }
    }
    if !manual && host.config("update")?.0 != *cfg {
        return Err("设置已更改".into());
    }
    result["message"] = json!(swap::apply(
        host,
        id,
        if manual { op } else { "apply" },
        policy,
        &index
    )?);
    Ok(result)
}
impl Update {
    fn schedule(&mut self) {
        self.wake = Instant::now() + Duration::from_secs(3600 * self.cfg["check_hours"].as_u64().unwrap_or(24));
    }
    fn start_job(&self, op: &str, mut ids: Vec<String>) -> peer::Result<Value> {
        if ids.is_empty() || ids.len() > 256 || !ids.iter().all(|s| valid(s) && source::safe(s)) {
            return Err("invalid_targets");
        }
        ids.sort();
        ids.dedup();
        ids.sort_by_key(|s| matches!(s.as_str(), "manager" | "update"));
        let mut state = self.progress.lock().map_err(|_| "state")?;
        if state.busy {
            return Err("busy");
        }
        state.busy = true;
        state.percent = 0;
        state.message = "准备中".into();
        let (shared, host, cfg, op) = (
            self.progress.clone(),
            self.host.clone(),
            self.cfg.clone(),
            op.to_owned(),
        );
        std::thread::spawn(move || {
            for (i, id) in ids.iter().enumerate() {
                shared.lock().unwrap().message = format!("正在处理：{id}");
                let row = process(&host, &cfg, id, &op).unwrap_or_else(|e| json!({"error":e,"message":e}));
                let msg = format!("{id} · {op} · {}", row["message"].as_str().unwrap_or(""));
                log(&host, &msg);
                let mut state = shared.lock().unwrap();
                state.results.insert(id.clone(), row);
                state.message = msg;
                state.percent = (i + 1) * 100 / ids.len();
            }
            shared.lock().unwrap().busy = false;
        });
        Ok(json!({"queued":true}))
    }
    fn list(&self) -> peer::Result<Value> {
        let mut items = BTreeMap::new();
        items.insert(
            "manager".to_owned(),
            json!(current(&self.host, "manager").map_err(|_| "manager_status")?),
        );
        for v in self.host.list().map_err(|_| "list")? {
            if let Some(id) = v["id"].as_str().filter(|s| valid(s)) {
                items.insert(id.to_owned(), v["installed"]["version"].clone());
            }
        }
        for id in self.cfg["plugins"].as_object().into_iter().flatten().map(|(k, _)| k) {
            items.entry(id.clone()).or_default();
        }
        if let Ok((groups, _)) = self.host.groups() {
            for key in groups.members() {
                items.entry(key).or_default();
            }
        }
        let state = self.progress.lock().map_err(|_| "state")?;
        let rows: Vec<_> = items
            .into_iter()
            .map(|(id, version)| {
                let mut row = state.results.get(&id).cloned().unwrap_or(json!({}));
                row["id"] = json!(id);
                row["current"] = version;
                row["backup"] = json!(swap::backup(&swap::data(&self.host).join("packages").join(&id)).is_ok());
                let policy = source::policy(&self.cfg, &id);
                let present = |k: &str| policy[k].as_str().is_some_and(|v| !v.is_empty());
                row["configured"] = json!(present("source") && (present("sha256") || present("public_key")));
                row["auto_update"] = json!(source::policy(&self.cfg, &id)["auto_update"] == true);
                row
            })
            .collect();
        Ok(json!({"items":rows,"busy":state.busy,"progress":state.percent,"message":state.message}))
    }
}
impl peer::Service for Update {
    type Settings = Value;
    fn validate(c: &Value) -> peer::Result<()> {
        if source::validate(c) {
            Ok(())
        } else {
            Err("invalid_update_policy")
        }
    }
    fn start(cfg: Value) -> peer::Result<Self> {
        let mut s = Self {
            host: Host::locate().map_err(|_| "root")?,
            cfg,
            progress: Arc::default(),
            wake: Instant::now(),
        };
        s.schedule();
        Ok(s)
    }
    fn reload(&mut self, cfg: Value) -> peer::Result<()> {
        let mut state = self.progress.lock().map_err(|_| "state")?;
        state
            .results
            .retain(|id, _| source::policy(&self.cfg, id) == source::policy(&cfg, id));
        drop(state);
        self.cfg = cfg;
        self.schedule();
        Ok(())
    }
    fn next(&self) -> Option<Instant> {
        Some(self.wake)
    }
    fn tick(&mut self) {
        self.schedule();
        let mut ids: Vec<_> = self.cfg["plugins"].as_object().unwrap().keys().cloned().collect();
        ids.push("manager".into());
        ids.retain(|id| {
            source::policy(&self.cfg, id)["source"]
                .as_str()
                .is_some_and(|s| !s.is_empty())
        });
        if !ids.is_empty() {
            if let Err(e) = self.start_job("auto", ids) {
                log(&self.host, e)
            }
        }
    }
    fn call(&mut self, m: &str, p: &Value) -> peer::Result<Value> {
        match m {
            "update.open" => {
                let host = self.host.clone();
                if !WINDOW.swap(true, Ordering::AcqRel) {
                    std::thread::spawn(move || {
                        open(&host);
                        WINDOW.store(false, Ordering::Release);
                    });
                } else {
                    focus();
                }
                Ok(json!({"opened":true}))
            }
            "update.history" => {
                let s = fs::read_to_string(swap::data(&self.host).join("history.log")).unwrap_or_default();
                Ok(json!(s.lines().rev().take(60).collect::<Vec<_>>().join("\r\n")))
            }
            "update.list" => self.list(),
            "update.check" | "update.install" | "update.apply" | "update.remove" | "update.rollback" => {
                if m != "update.check" && p["confirmed"] != true {
                    return Err("confirmation_required");
                }
                let ids = serde_json::from_value(p["plugins"].clone()).map_err(|_| "plugins")?;
                self.start_job(&m[7..], ids)
            }
            _ => Err("unsupported"),
        }
    }
}
fn main() -> ExitCode {
    match std::env::args().nth(1).as_deref() {
        Some("--managed") => {
            // Descendants must not keep the host's stdio pipes open while waiting for its exit.
            unsafe {
                use windows_sys::Win32::{Foundation::*, System::Console::*};
                for id in [STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE] {
                    SetHandleInformation(GetStdHandle(id), HANDLE_FLAG_INHERIT, 0);
                }
            }
            return peer::run::<Update>("update", env!("CARGO_PKG_VERSION"));
        }
        Some("--finish") => {
            if swap::finish().is_err() {
                return ExitCode::FAILURE;
            }
        }
        Some("--ready") => {
            let Ok(h) = Host::locate() else {
                return ExitCode::FAILURE;
            };
            let pid = std::env::args().nth(2).and_then(|s| s.parse::<u32>().ok());
            if !h.get("info", "").is_ok_and(|r| r["pid"] == json!(pid))
                || !h.get("status", "update").is_ok_and(|r| r["state"] == "ready")
            {
                return ExitCode::FAILURE;
            }
        }
        _ => {
            if let Ok(host) = Host::locate() {
                open(&host)
            }
        }
    }
    ExitCode::SUCCESS
}
