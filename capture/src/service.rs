//! Business state. Neither a settings window nor its message queue owns the schedule.
use crate::{
    desktop, now, schedule,
    settings::{Config, Settings},
    Result,
};
use std::time::Duration;
use windows_sys::Win32::Foundation::SYSTEMTIME;

pub enum Action {
    Save(Settings),
    Enable(bool),
    Reload,
    Now,
    Open,
}

pub struct Capture {
    config: Config,
    slot: u64,
    pub last: String,
}
impl Capture {
    pub fn new(config: Config) -> Self {
        let slot = schedule::next(&now(), config.settings.interval_minutes).0;
        Self {
            config,
            slot,
            last: String::new(),
        }
    }
    pub fn settings(&self) -> &Settings {
        &self.config.settings
    }
    pub fn next(&self) -> Option<u64> {
        self.settings().enabled.then_some(self.slot)
    }

    // Arm the next slot before attempting I/O. A failed or skipped shot is not retried.
    pub fn tick(&mut self, time: SYSTEMTIME) -> Duration {
        let due = self.next().is_some_and(|slot| schedule::due(&time, slot));
        let (slot, delay) = schedule::next(&time, self.settings().interval_minutes);
        self.slot = slot;
        if due {
            let _ = self.shoot();
            return Duration::ZERO;
        }
        Duration::from_millis(if self.settings().enabled {
            delay.min(30000)
        } else {
            30000
        })
    }
    fn shoot(&mut self) -> Result<()> {
        let result = desktop::save(&self.config);
        self.last = match &result {
            Ok(msg) => msg.clone(),
            Err(e) => e.to_string(),
        };
        result.map(drop)
    }
    pub fn execute(&mut self, action: Action) -> Result<()> {
        match action {
            Action::Now => return self.shoot(),
            Action::Open => return desktop::open(&self.config.directory()),
            Action::Save(next) => self.config.save(next)?,
            Action::Enable(enabled) => self.config.save(Settings {
                enabled,
                ..self.settings().clone()
            })?,
            Action::Reload => self.config.reload()?,
        }
        self.slot = schedule::next(&now(), self.settings().interval_minutes).0;
        Ok(())
    }
}
