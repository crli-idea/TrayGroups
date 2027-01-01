use crate::{
    config::{Config, Settings},
    failure::transport_failure,
    job::Job,
    mapping::{active, Target},
    Result,
};
use std::{
    collections::BTreeMap,
    fs::{self, OpenOptions},
    io::Write,
    path::Path,
    time::{Duration, Instant, SystemTime, UNIX_EPOCH},
};
use windows_sys::Win32::Foundation::{ERROR_NOT_CONNECTED, ERROR_RETRY};

pub struct Drive {
    pub target: Target,
    pub state: &'static str,
    pub code: i32,
    pub misses: u8,
    retry: Instant,
    cooldown: u64,
    job: Option<Job>,
}
impl Drive {
    fn new(target: Target, now: Instant) -> Self {
        Self {
            target,
            state: "等待检测",
            code: 0,
            misses: 0,
            retry: now,
            cooldown: 60,
            job: None,
        }
    }
    fn update(&mut self, target: Target, now: Instant) {
        if self.target.remote != target.remote {
            *self = Self::new(target, now);
        } else if target.volume != self.target.volume {
            self.target = target;
            self.misses = 0;
            self.code = 0;
        }
    }
    fn observe(&mut self, code: i32) {
        self.code = code;
        if code == 0 {
            self.state = "正常";
            self.misses = 0;
            self.cooldown = 60;
        } else if transport_failure(code) {
            self.misses = self.misses.saturating_add(1);
            self.state = "无法读取";
        } else {
            self.misses = 0;
            self.state = "无法确认";
        }
    }
    fn eligible(&self, cfg: Settings, now: Instant, manual: bool) -> bool {
        (manual || cfg.auto_repair)
            && self.misses >= cfg.failure_threshold
            && now >= self.retry
            && (self.target.volume.is_empty() || self.target.matches())
    }
    fn backoff(&mut self, now: Instant) {
        self.retry = now + Duration::from_secs(self.cooldown);
        self.cooldown = (self.cooldown * 2).min(600);
        self.misses = 0;
    }
    fn start(&mut self, home: &Path, now: Instant, repair: bool) {
        match Job::start(home, &self.target, repair) {
            Ok(job) => {
                self.job = Some(job);
                self.state = if repair { "正在重连" } else { "正在检测" };
                if repair {
                    self.backoff(now);
                }
            }
            Err(_) => {
                self.state = "检测组件不可用";
                self.misses = 0;
            }
        }
    }
    fn check(&mut self, home: &Path, cfg: Settings, now: Instant) {
        if !self.target.volume.is_empty() && !self.target.matches() {
            self.state = "盘符被占用";
            self.misses = 0;
        } else if self.target.volume.is_empty() {
            self.observe(ERROR_NOT_CONNECTED as i32);
            self.state = "未连接";
            if self.eligible(cfg, now, false) {
                self.start(home, now, true)
            }
        } else {
            self.start(home, now, false)
        }
    }
    fn finish(&mut self, home: &Path, program: &Path, cfg: Settings, now: Instant, repair: bool, code: i32) {
        if repair {
            self.state = if code == 0 { "等待复查" } else { "重连推迟" };
            self.code = code;
        } else {
            self.observe(code);
        }
        log(home, self);
        if !repair && self.eligible(cfg, now, false) && active() && self.target.unchanged() {
            self.start(program, now, true);
            log(home, self);
        }
    }
}
fn log(home: &Path, d: &Drive) {
    let dir = home.join("logs");
    if fs::create_dir_all(&dir).is_err() {
        return;
    }
    let path = dir.join("sshfs.log");
    if fs::metadata(&path).is_ok_and(|m| m.len() > 512 * 1024) {
        let _ = fs::rename(&path, dir.join("sshfs.log.1"));
    }
    if let Ok(mut f) = OpenOptions::new().create(true).append(true).open(path) {
        let ts = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap_or_default()
            .as_secs();
        let _ = writeln!(
            f,
            "{ts} {} {} win32={} failures={}",
            d.target.drive, d.state, d.code, d.misses
        );
    }
}

pub struct Watch {
    program: std::path::PathBuf,
    pub config: Config,
    pub drives: BTreeMap<String, Drive>,
    next: Instant,
}
impl Watch {
    pub fn new(config: Config, program: std::path::PathBuf) -> Self {
        Self {
            config,
            program,
            drives: BTreeMap::new(),
            next: Instant::now(),
        }
    }
    pub fn save(&mut self, cfg: Settings) -> Result<()> {
        self.config.save(cfg)?;
        self.next = Instant::now();
        Ok(())
    }
    pub fn scan(&mut self) {
        let now = Instant::now();
        let cfg = self.config.settings;
        let home = &self.config.home;
        let unlocked = active();
        let mut next = BTreeMap::new();
        for t in ('A'..='Z').filter_map(Target::saved) {
            let mut d = self
                .drives
                .remove(&t.drive)
                .unwrap_or_else(|| Drive::new(t.clone(), now));
            if d.job.is_none() {
                d.update(t, now);
                if !unlocked {
                    d.state = "会话暂停";
                    d.misses = 0;
                } else {
                    d.check(&self.program, cfg, now);
                    if d.job.as_ref().is_none_or(|j| j.repair) {
                        log(home, &d)
                    }
                }
            }
            next.insert(d.target.drive.clone(), d);
        }
        self.drives = next;
        self.next = now + Duration::from_secs(cfg.interval_seconds);
    }
    pub fn retry(&mut self, target: &Target) -> Result<()> {
        let d = self.drives.get_mut(&target.drive).ok_or("映射已变化，请重新检测。")?;
        if &d.target != target || !target.unchanged() {
            return Err("映射已变化，请重新检测。");
        }
        if !active() {
            return Err("会话已暂停。");
        }
        if d.job.is_some() {
            return Err("正在处理，请稍后再试。");
        }
        if !d.eligible(self.config.settings, Instant::now(), true) {
            return Err("尚未达到连续失败次数、盘符被占用或仍在冷却。");
        }
        d.start(&self.program, Instant::now(), true);
        log(&self.config.home, d);
        if d.job.is_none() {
            return Err("检测组件不可用。");
        }
        Ok(())
    }
    pub fn tick(&mut self) -> (Duration, bool) {
        let now = Instant::now();
        let mut pending = false;
        let mut changed = false;
        for d in self.drives.values_mut() {
            let Some(job) = &mut d.job else { continue };
            if let Some(code) = job.poll(now) {
                changed = true;
                let repair = job.repair;
                d.job = None;
                if !repair && !d.target.unchanged() {
                    d.observe(ERROR_RETRY as i32);
                    self.next = now;
                    continue;
                }
                d.finish(
                    &self.config.home,
                    &self.program,
                    self.config.settings,
                    now,
                    repair,
                    code,
                );
                if repair {
                    self.next = self.next.min(now + Duration::from_secs(2))
                }
            }
            pending |= d.job.is_some();
        }
        if now >= self.next {
            self.scan();
            changed = true;
            pending = self.drives.values().any(|d| d.job.is_some());
        }
        let wait = self.next.saturating_duration_since(now);
        let wait = if pending {
            wait.min(Duration::from_millis(150))
        } else {
            wait
        };
        (wait, changed)
    }
}

#[cfg(test)]
#[path = "../test/policy.rs"]
mod tests;
