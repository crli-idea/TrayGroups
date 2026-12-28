use super::{panel, protocol, App, Duration, Result};
use serde_json::{json, Value};
impl App {
    pub(super) fn command(&mut self) -> Result<bool> {
        let (when, r) = match self.inbox.try_recv() {
            Ok(item) => item,
            Err(std::sync::mpsc::TryRecvError::Empty) => return Ok(false),
            Err(std::sync::mpsc::TryRecvError::Disconnected) => return Ok(true),
        };
        let result = if self.instance != r.instance {
            Err("wrong_instance")
        } else if r.id <= self.last_id {
            Err("stale_request")
        } else if when.elapsed() >= Duration::from_millis(r.timeout_ms) {
            Err("expired")
        } else if r.method == "stop" {
            self.stop_id = Some(r.id);
            return Ok(true);
        } else {
            self.last_id = r.id;
            self.invoke(&r)
        };
        let failed_start = r.method == "start" && result.is_err() && self.revision.is_none();
        // A failed start lets the manager reap us immediately after the reply.
        // Unfold any partial changes before returning the error.
        if failed_start && self.registered && self.state.restore().is_err() {
            protocol::reply(r.id, &r.instance, Err("recovery_pending"));
            return Ok(true);
        }
        Ok(!protocol::reply(r.id, &r.instance, result) || failed_start)
    }

    fn configure(&mut self, r: &protocol::Request) -> Result<()> {
        let first = r.method == "start";
        if first != self.revision.is_none() {
            return Err("wrong_phase");
        }
        let cfg = protocol::settings(r)?;
        if self.revision.is_some_and(|v| v > cfg.revision) {
            return Err("stale_revision");
        }
        self.anchor = None;
        self.click = None;
        panel::close(self.entry.hwnd);
        if first {
            self.state.restore()?;
            self.state.paused = false;
            self.state.settings = cfg.settings;
            // Register a working entry before folding any icons on behalf of the user.
            self.arm()?;
            self.state.refresh()?;
        } else {
            let old = std::mem::replace(&mut self.state.settings, cfg.settings);
            if let Err(e) = self.arm().and_then(|_| self.state.refresh()) {
                self.state.settings = old;
                self.arm()
                    .and_then(|_| self.state.sync())
                    .map_err(|_| "rollback_pending")?;
                return Err(e);
            }
        }
        self.revision = Some(cfg.revision);
        Ok(())
    }

    fn invoke(&mut self, r: &protocol::Request) -> Result<Value> {
        let h = self.entry.hwnd;
        match r.method.as_str() {
            "validate" => {
                protocol::settings(r)?;
                return Ok(json!({"valid":true}));
            }
            "start" | "reload" => self.configure(r)?,
            _ if self.revision.is_none() => return Err("not_ready"),
            "tray.list" => return self.state.report(),
            "tray.open" => panel::open(h, self.state.panel()?),
            "tray.assign" => {
                let key = r.params["key"].as_str().ok_or("missing_key")?;
                let group = r.params["group"].as_str().ok_or("missing_group")?;
                self.state.assign(key, group.trim(), None)?;
                panel::close(h);
            }
            "tray.refresh" => self.state.refresh()?,
            "tray.restore" | "tray.resume" => {
                self.anchor = None;
                self.click = None;
                panel::close(h);
                self.state.paused = r.method == "tray.restore";
                self.state.sync()?;
            }
            _ => return Err("unknown_method"),
        }
        Ok(json!({"ready":true,"applied":true,"revision":self.revision,
            "paused":self.state.paused,"owned":self.state.owned.len()}))
    }
}
