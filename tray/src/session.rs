use crate::{
    config::{replace, Config},
    identity::{resolve, Identity, Match},
    shell::{self, Icon},
};

use std::{
    fs, io,
    path::PathBuf,
    time::{Duration, Instant},
};

pub type Result<T> = std::result::Result<T, &'static str>;

pub const SYNC_PERIOD: Duration = Duration::from_secs(15);

pub struct Session {
    journal: PathBuf,
    config: Config,
    path: PathBuf,
    pub owned: Vec<Identity>,
    // Explorer drops the notification text from its snapshot while an icon is hidden.
    // Keep only this session's last visible text; never persist it with the journal.
    tips: Vec<(Identity, String)>,
    display: Option<(Instant, Vec<Caption>)>,
    pub paused: bool,
}

// Only read-only views reuse metadata. No HICON, window or COM object is retained.
struct Caption {
    button: Identity,
    guid: Option<String>,
    hidden: bool,
    verified: bool,
    text: String,
}

pub struct Row {
    pub icon: Icon,
    pub rule: Match,
}

#[derive(Clone, Copy, PartialEq)]
pub enum Access {
    Editable,
    HiddenByOwner,
    Unverified,
    Ambiguous,
}

impl Session {
    pub fn access(&self, row: &Row) -> Access {
        if row.icon.hidden && !self.owned.contains(&row.icon.identity) {
            Access::HiddenByOwner
        } else if !row.icon.verified {
            Access::Unverified
        } else if row.rule.key.is_none() {
            Access::Ambiguous
        } else {
            Access::Editable
        }
    }

    pub fn action(&mut self, name: &str) -> Result<()> {
        match name {
            "refresh" => self.refresh(),
            "restore" | "resume" => self.set_paused(name == "restore"),
            _ => Err("unsupported"),
        }
    }

    pub fn load(dir: PathBuf) -> Result<Self> {
        let journal = dir.join("restore.json");
        let owned = match fs::read(&journal) {
            Ok(bytes) => serde_json::from_slice::<Vec<Identity>>(&bytes).map_err(|_| "invalid_journal")?,
            Err(e) if e.kind() == io::ErrorKind::NotFound => vec![],
            Err(_) => return Err("journal_read"),
        };
        Ok(Self {
            config: Config::default(),
            path: dir.join("config.yml"),
            journal,
            owned,
            tips: vec![],
            display: None,
            paused: true,
        })
    }

    fn persist(&mut self, next: Vec<Identity>) -> Result<()> {
        if next == self.owned {
            return Ok(());
        }
        if next.is_empty() {
            fs::remove_file(&self.journal).map_err(|_| "journal_delete")?;
        } else {
            replace(&self.journal, &serde_json::to_vec(&next).map_err(|_| "journal_encode")?)?;
        }
        self.tips.retain(|(id, _)| next.contains(id));
        self.owned = next;
        Ok(())
    }

    pub fn set_paused(&mut self, paused: bool) -> Result<()> {
        if paused {
            self.restore()?;
        }
        self.config.commit(&self.path, self.config.set_fold(!paused))?;
        self.paused = paused;
        self.sync()
    }

    pub fn initialize(&mut self) -> Result<()> {
        self.restore()?;
        self.refresh()
    }

    pub fn refresh(&mut self) -> Result<()> {
        self.config = Config::load(&self.path)?;
        self.paused = !self.config.fold;
        self.sync()
    }

    // Recheck the selected owner after the user finishes editing.
    pub fn assign(&mut self, expected: &Row, name: Option<String>) -> Result<()> {
        let key = expected.rule.key.as_deref().ok_or("ambiguous")?;
        let name = match name.as_deref().map(str::trim) {
            Some("") => return Err("empty_group"),
            Some(text) => text,
            None => "",
        };
        let rows = self.rows()?;
        let row = rows
            .iter()
            .find(|r| r.rule.key.as_deref() == Some(key))
            .ok_or("stale_icon")?;
        if expected.icon.identity != row.icon.identity || self.access(row) != Access::Editable {
            return Err("unverified_icon");
        }
        self.config.commit(&self.path, self.config.change(key, name)?)?;
        self.sync()
    }

    pub fn group_names(&self) -> impl Iterator<Item = &String> {
        self.config
            .groups
            .values()
            .collect::<std::collections::BTreeSet<_>>()
            .into_iter()
    }

    // Clicks, changes, folding and recovery always use live Explorer data.
    pub fn rows(&self) -> Result<Vec<Row>> {
        Ok(self.match_icons(shell::scan(&self.owned)?))
    }

    fn remember(&mut self, rows: &[Row]) {
        let captions = rows
            .iter()
            .map(|r| {
                let mut button = r.icon.identity.clone();
                let guid = button.guid.take();
                Caption {
                    button,
                    guid,
                    hidden: r.icon.hidden,
                    verified: r.icon.verified,
                    text: r.icon.label.clone(),
                }
            })
            .collect();
        self.display = Some((Instant::now(), captions));
    }

    fn cached(&self, icons: &mut [Icon]) -> bool {
        if let Some((_, captions)) = self.display.as_ref().filter(|(at, items)| {
            at.elapsed() < SYNC_PERIOD
                && items.len() == icons.len()
                && items
                    .iter()
                    .zip(icons.iter())
                    .all(|(c, i)| c.button == i.identity && c.hidden == i.hidden)
        }) {
            for (icon, c) in icons.iter_mut().zip(captions) {
                icon.identity.guid.clone_from(&c.guid);
                icon.verified = c.verified;
                icon.label.clone_from(&c.text);
            }
            return true;
        }
        false
    }

    pub fn editor_rows(&mut self) -> Result<Vec<Row>> {
        let mut icons = shell::buttons()?;
        if self.cached(&mut icons) {
            return Ok(self.match_icons(icons));
        }
        crate::registration::verify(&mut icons, &self.owned);
        let rows = self.match_icons(icons);
        self.remember(&rows);
        Ok(rows)
    }

    fn match_icons(&self, mut icons: Vec<Icon>) -> Vec<Row> {
        for icon in &mut icons {
            if icon.hidden && icon.verified && icon.label.is_empty() {
                if let Some((_, tip)) = self.tips.iter().find(|(id, _)| id == &icon.identity) {
                    icon.label.clone_from(tip);
                }
            }
        }
        let matches = resolve(icons.iter().map(|i| &i.identity), &self.config.groups);
        icons
            .into_iter()
            .zip(matches)
            .map(|(icon, rule)| Row { icon, rule })
            .collect()
    }

    fn wanted(&self, r: &Row) -> bool {
        !self.paused && r.rule.group.is_some() && r.icon.verified
    }

    pub fn sync(&mut self) -> Result<()> {
        self.reconcile(self.rows()?).map(drop)
    }

    // Recheck the committed state in Explorer. Never infer success from NIM_MODIFY alone.
    fn reconcile(&mut self, rows: Vec<Row>) -> Result<Vec<Row>> {
        self.display = None;
        let mut dirty = false;
        let mut plan = self.owned.clone();
        for r in &rows {
            let id = &r.icon.identity;
            if self.wanted(r) && !r.icon.hidden && !plan.contains(id) {
                plan.push(id.clone());
            }
        }
        self.persist(plan)?;
        for r in &rows {
            let hide = self.wanted(r);
            if r.icon.hidden != hide && self.owned.contains(&r.icon.identity) {
                if hide {
                    self.tips.retain(|(id, _)| id != &r.icon.identity);
                    if !r.icon.label.is_empty() {
                        self.tips.push((r.icon.identity.clone(), r.icon.label.clone()));
                    }
                }
                shell::set_hidden(&r.icon, hide);
                dirty = true;
            }
        }
        let after = if dirty { self.rows()? } else { rows };
        let mut pending = vec![];
        let mut failed = false;
        for id in &self.owned {
            if let Some(r) = after.iter().find(|r| r.icon.identity == *id) {
                if r.icon.hidden {
                    pending.push(id.clone());
                }
                failed |= r.icon.hidden != self.wanted(r);
            } else if shell::owner_pid(id.window as _) == id.pid
                && shell::process(id.pid).is_none_or(|(t, _)| t == id.started)
            {
                // A temporarily inaccessible owner is not proof that it exited.
                pending.push(id.clone());
                failed = true;
            }
        }
        self.persist(pending)?;
        if failed {
            return Err("visibility_unconfirmed");
        }
        self.remember(&after);
        Ok(after)
    }

    pub fn restore(&mut self) -> Result<()> {
        self.paused = true;
        if self.owned.is_empty() {
            return Ok(());
        }
        self.sync()
    }

    pub fn panel(&mut self) -> Result<Vec<Row>> {
        // Reuse captions only for an unchanged toolbar. A temporary click lease or
        // a newly visible icon still needs a real reconciliation before display.
        let mut icons = shell::buttons()?;
        let mut rows = if self.cached(&mut icons) {
            let rows = self.match_icons(icons);
            if rows.iter().any(|r| self.wanted(r) && !r.icon.hidden)
                || self
                    .owned
                    .iter()
                    .any(|id| !rows.iter().any(|r| r.icon.identity == *id && self.wanted(r)))
            {
                self.reconcile(self.rows()?)?
            } else {
                rows
            }
        } else {
            crate::registration::verify(&mut icons, &self.owned);
            self.reconcile(self.match_icons(icons))?
        };
        rows.retain(|r| r.icon.hidden && r.icon.verified && self.owned.contains(&r.icon.identity));
        rows.sort_by(|a, b| a.rule.group.cmp(&b.rule.group));
        Ok(rows)
    }
}
