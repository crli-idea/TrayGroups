#![cfg_attr(not(test), windows_subsystem = "windows")]
mod desktop;
mod schedule;

use peer::{Result, Service};
use serde::Deserialize;
use serde_json::{json, Value};
use std::{
    fs,
    path::PathBuf,
    time::{Duration, Instant},
};
use windows_sys::Win32::{System::SystemInformation::GetLocalTime, UI::HiDpi::*};

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Settings {
    output_directory: PathBuf,
    interval_minutes: u32,
    file_name_format: String,
}

struct Capture {
    cfg: Settings,
    wake: Instant,
    next_slot: u64,
    paused: bool,
    last: Value,
}

fn local_time() -> windows_sys::Win32::Foundation::SYSTEMTIME {
    let mut t = Default::default();
    unsafe {
        GetLocalTime(&mut t);
    }
    t
}

impl Capture {
    fn schedule(&mut self) {
        let t = local_time();
        let (slot, delay) = schedule::next(&t, self.cfg.interval_minutes);
        self.next_slot = slot;
        // Re-evaluate wall time after sleep, timezone changes and DST.
        self.wake = Instant::now() + Duration::from_millis(delay.min(30_000));
    }
    fn shoot(&mut self) -> Result<Value> {
        let outcome = self.save();
        self.last = match &outcome {
            Ok(v) => v.clone(),
            Err(e) => json!({"error":e}),
        };
        outcome
    }
    fn save(&self) -> Result<Value> {
        if !desktop::unlocked() {
            return Err("locked");
        }
        let t = local_time();
        let stem = schedule::format(&self.cfg.file_name_format, &t)?;
        let dir = self
            .cfg
            .output_directory
            .join(schedule::format("yyyy-MM-dd", &t)?);
        fs::create_dir_all(&dir).map_err(|_| "create_directory")?;
        let tmp = dir.join(format!(".capture-{}.tmp", std::process::id()));
        let file = fs::File::create_new(&tmp).map_err(|_| "create_image")?;
        let result = (|| {
            let mut report = desktop::png(&file)?;
            file.sync_all().map_err(|_| "flush")?;
            drop(file);
            if !desktop::unlocked() {
                return Err("locked");
            }
            for n in 1..=9999 {
                let name = if n == 1 {
                    format!("{stem}.png")
                } else {
                    format!("{stem}_{n}.png")
                };
                let path = dir.join(name);
                // Windows MoveFileW never replaces an existing screenshot.
                if desktop::publish(&tmp, &path)? {
                    report["file"] = json!(path);
                    return Ok(report);
                }
            }
            Err("name_exhausted")
        })();
        if result.is_err() {
            let _ = fs::remove_file(tmp);
        }
        result
    }
}

impl Service for Capture {
    type Settings = Settings;
    fn validate(s: &Settings) -> Result<()> {
        if !(1..=1440).contains(&s.interval_minutes) {
            return Err("interval_minutes");
        }
        let dir = s.output_directory.to_str().ok_or("output_directory")?;
        if dir.trim().is_empty()
            || dir.contains(['\0', '<', '>', '"', '|', '?', '*', '\n', '\r'])
            || dir
                .char_indices()
                .any(|(i, c)| c == ':' && (i != 1 || !s.output_directory.is_absolute()))
        {
            return Err("output_directory");
        }
        schedule::format(&s.file_name_format, &local_time())?;
        Ok(())
    }
    fn start(mut cfg: Settings) -> Result<Self> {
        if cfg.output_directory.is_relative() {
            let exe = std::env::current_exe().map_err(|_| "location")?;
            cfg.output_directory = exe
                .ancestors()
                .nth(3)
                .ok_or("location")?
                .join(cfg.output_directory);
        }
        let mut task = Self {
            cfg,
            wake: Instant::now(),
            next_slot: 0,
            paused: false,
            last: Value::Null,
        };
        task.schedule();
        Ok(task)
    }
    fn reload(&mut self, cfg: Settings) -> Result<()> {
        self.cfg = Self::start(cfg)?.cfg;
        self.schedule();
        Ok(())
    }
    fn next(&self) -> Option<Instant> {
        (!self.paused).then_some(self.wake)
    }
    fn tick(&mut self) {
        let t = local_time();
        if schedule::due(&t, self.next_slot) {
            let _ = self.shoot();
        }
        self.schedule();
    }
    fn call(&mut self, method: &str, _: &Value) -> Result<Value> {
        match method {
            "capture.now" => return self.shoot(),
            "capture.pause" => self.paused = true,
            "capture.resume" => {
                self.paused = false;
                self.schedule();
            }
            "capture.status" => (),
            _ => return Err("unknown_method"),
        }
        Ok(
            json!({"paused":self.paused,"interval_minutes":self.cfg.interval_minutes,
            "next_hh_mm":(!self.paused).then(||format!("{:02}:{:02}",self.next_slot%1440/60,self.next_slot%60)),
            "last":self.last}),
        )
    }
}

fn main() -> std::process::ExitCode {
    unsafe {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    peer::run::<Capture>(env!("CARGO_PKG_NAME"), env!("CARGO_PKG_VERSION"))
}
