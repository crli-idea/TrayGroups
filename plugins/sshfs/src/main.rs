#![cfg_attr(not(test), windows_subsystem = "windows")]
mod mapping;
mod repair;

use mapping::{active, endpoint, Target};
use peer::{Result, Service};
use serde::Deserialize;
use serde_json::{json, Value};
use std::{
    collections::BTreeMap,
    io::Write,
    os::windows::process::CommandExt,
    process::{Child, Command, ExitCode, Stdio},
    time::{Duration, Instant},
};
use windows_sys::Win32::System::Threading::CREATE_NO_WINDOW;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Settings {
    drive: String,
    remote: String,
    interval_seconds: u64,
    auto_repair: bool,
}

impl Settings {
    fn accepts(&self, t: &Target) -> bool {
        self.drive.is_empty()
            || (self.drive.eq_ignore_ascii_case(&t.drive) && self.remote == t.remote)
    }
}

struct Job {
    child: Child,
    deadline: Instant,
    repairing: bool,
}

impl Drop for Job {
    fn drop(&mut self) {
        if !matches!(self.child.try_wait(), Ok(Some(_))) {
            let _ = self.child.kill();
            let _ = self.child.wait();
        }
    }
}

impl Job {
    fn probe(t: &Target, repairing: bool) -> Result<Self> {
        let mut child = Command::new(std::env::current_exe().map_err(|_| "location")?)
            .arg("--worker")
            .creation_flags(CREATE_NO_WINDOW)
            .stdin(Stdio::piped())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
            .map_err(|_| "worker")?;
        let mut input = child.stdin.take().ok_or("stdin")?;
        let job = Self {
            child,
            repairing,
            deadline: Instant::now() + Duration::from_millis(if repairing { 26000 } else { 2500 }),
        };
        let data = serde_json::to_vec(&(t, repairing)).map_err(|_| "encode")?;
        input.write_all(&data).map_err(|_| "worker")?;
        Ok(job)
    }
}

struct Drive {
    target: Target,
    job: Option<Job>,
    wake: Instant,
    misses: u8,
    retry: Instant,
    state: &'static str,
    code: i32,
}

impl Drive {
    fn new(target: Target, now: Instant) -> Self {
        Self {
            target,
            job: None,
            wake: now,
            misses: 0,
            retry: now,
            state: "waiting",
            code: 0,
        }
    }
    fn step(&mut self, cfg: &Settings, now: Instant, manual: bool) {
        if let Some(job) = &mut self.job {
            let result = job.child.try_wait();
            if matches!(result, Ok(None)) && now < job.deadline {
                return;
            }
            self.code = result.ok().flatten().and_then(|s| s.code()).unwrap_or(1460);
            let repairing = job.repairing;
            self.job = None;
            if repairing {
                self.state = if self.code == 0 {
                    "verifying"
                } else {
                    "deferred"
                };
                self.wake = now + Duration::from_secs(2);
                return;
            }
            if self.code == 0 {
                self.state = "readable";
                self.misses = 0;
                self.wake = now + Duration::from_secs(cfg.interval_seconds);
                return;
            }
            // Permissions, stale identities and an inactive session do not
            // establish a broken transport. Never unmount on those errors.
            if !transport_failure(self.code) {
                self.misses = 0;
                self.state = "blocked";
                self.wake = now + Duration::from_secs(cfg.interval_seconds);
                return;
            }
            self.misses = self.misses.saturating_add(1);
            self.state = "unreadable";
            self.wake = now + Duration::from_secs(cfg.interval_seconds);
        }
        if !self.target.volume.is_empty() && !self.target.matches() {
            self.state = "occupied";
            return;
        }
        if !active() {
            self.state = "inactive";
            return;
        }
        let missing = self.target.volume.is_empty();
        let recover =
            (manual || cfg.auto_repair) && (missing || self.misses >= 3) && now >= self.retry;
        if !recover && missing {
            self.state = "disconnected";
            return;
        }
        if !recover && now < self.wake {
            return;
        }
        if recover {
            self.retry = now + Duration::from_secs(600);
            self.misses = 0;
        }
        self.wake = now + Duration::from_secs(cfg.interval_seconds);
        self.job = Job::probe(&self.target, recover).ok();
        self.state = if self.job.is_none() {
            "worker_failed"
        } else if recover {
            "repairing"
        } else {
            "checking"
        };
    }
}

struct Watch {
    cfg: Settings,
    drives: BTreeMap<String, Drive>,
    wake: Instant,
}

impl Watch {
    fn check(&mut self, manual: bool) {
        let now = Instant::now();
        let mut next = BTreeMap::new();
        for t in ('A'..='Z')
            .filter_map(Target::saved)
            .filter(|t| self.cfg.accepts(t))
        {
            let mut d = self
                .drives
                .remove(&t.drive)
                .unwrap_or_else(|| Drive::new(t.clone(), now));
            if d.target != t && !d.job.as_ref().is_some_and(|j| j.repairing) {
                let retry = d.retry;
                d = Drive::new(t.clone(), now);
                d.retry = retry;
            }
            d.step(&self.cfg, now, manual);
            next.insert(t.drive, d);
        }
        self.drives = next;
        self.wake = now
            + if self.drives.values().any(|d| d.job.is_some()) {
                Duration::from_millis(250)
            } else {
                Duration::from_secs(self.cfg.interval_seconds)
            };
    }
}

impl Service for Watch {
    type Settings = Settings;
    fn validate(c: &Settings) -> Result<()> {
        if !(5..=3600).contains(&c.interval_seconds) {
            return Err("interval_seconds");
        }
        if c.drive.is_empty() && c.remote.is_empty() {
            return Ok(());
        }
        if c.drive.len() != 2
            || !c.drive.as_bytes()[0].is_ascii_alphabetic()
            || !c.drive.ends_with(':')
            || endpoint(&c.remote).is_none()
        {
            return Err("mapping");
        }
        Ok(())
    }
    fn start(cfg: Settings) -> Result<Self> {
        Ok(Self {
            cfg,
            drives: BTreeMap::new(),
            wake: Instant::now(),
        })
    }
    fn next(&self) -> Option<Instant> {
        Some(self.wake)
    }
    fn tick(&mut self) {
        self.check(false)
    }
    fn call(&mut self, method: &str, _: &Value) -> Result<Value> {
        match method {
            "sshfs.status" => (),
            "sshfs.check" | "sshfs.repair" => {
                for d in self.drives.values_mut() {
                    d.wake = Instant::now();
                }
                self.check(method == "sshfs.repair")
            }
            _ => return Err("unknown_method"),
        }
        let items:Vec<_>=self.drives.values().map(|d|json!({"drive":d.target.drive,"state":d.state,
            "failures":d.misses,"code":d.code,"retry_seconds":d.retry.saturating_duration_since(Instant::now()).as_secs()})).collect();
        Ok(json!({"drives":items,"automatic":self.cfg.auto_repair}))
    }
}

// Blocking filesystem and redirector calls never run on the protocol thread.
fn worker() -> i32 {
    let Ok((target, repairing)) =
        serde_json::from_reader::<_, (Target, bool)>(std::io::stdin().lock())
    else {
        return 87;
    };
    if !target.unchanged() || !active() {
        return 1237;
    }
    if repairing {
        repair::reconnect(&target) as i32
    } else {
        target.probe()
    }
}

fn transport_failure(code: i32) -> bool {
    use windows_sys::Win32::Foundation::*;
    matches!(
        code as u32,
        ERROR_BAD_NETPATH
            | ERROR_NETNAME_DELETED
            | ERROR_BAD_NET_NAME
            | ERROR_SEM_TIMEOUT
            | ERROR_NETWORK_UNREACHABLE
            | ERROR_CONNECTION_UNAVAIL
            | ERROR_NOT_CONNECTED
            | ERROR_DEVICE_NOT_CONNECTED
            | ERROR_TIMEOUT
            | ERROR_UNEXP_NET_ERR
            | ERROR_CONNECTION_ABORTED
            | ERROR_IO_DEVICE
    )
}

#[test]
fn permissions_cannot_trigger_remount() {
    assert!(!transport_failure(5));
    assert!(!transport_failure(1237));
    assert!(!transport_failure(-1));
    assert!(transport_failure(1460));
    assert!(transport_failure(64));
}

fn main() -> ExitCode {
    if std::env::args().nth(1).as_deref() == Some("--worker") {
        std::process::exit(worker());
    }
    peer::run::<Watch>(env!("CARGO_PKG_NAME"), env!("CARGO_PKG_VERSION"))
}
