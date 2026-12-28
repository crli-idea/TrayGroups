use crate::{
    identity::{resolve, validate_groups, Groups, Identity, Match, Settings},
    shell::{self, Icon},
};
use serde_json::{json, Value};
use std::{
    fs,
    io::{self, Write},
    path::PathBuf,
};

pub type Result<T> = std::result::Result<T, &'static str>;

pub struct Session {
    journal: PathBuf,
    groups: Groups,
    pub owned: Vec<Identity>,
    pub settings: Settings,
    pub paused: bool,
}

pub struct Row {
    pub icon: Icon,
    pub rule: Match,
}

impl Session {
    pub fn load(dir: PathBuf) -> Result<Self> {
        let journal = dir.join("restore.json");
        let owned = match fs::read(&journal) {
            Ok(bytes) => serde_json::from_slice::<Vec<Identity>>(&bytes).map_err(|_| "invalid_journal")?,
            Err(e) if e.kind() == io::ErrorKind::NotFound => vec![],
            Err(_) => return Err("journal_read"),
        };
        Ok(Self {
            groups: Groups::new(),
            journal,
            owned,
            settings: Settings::default(),
            paused: false,
        })
    }

    fn persist(&mut self, next: Vec<Identity>) -> Result<()> {
        if next == self.owned {
            return Ok(());
        }
        if next.is_empty() {
            fs::remove_file(&self.journal).map_err(|_| "journal_delete")?;
        } else {
            self.write(
                "restore.json",
                &serde_json::to_vec(&next).map_err(|_| "journal_encode")?,
            )?;
        }
        self.owned = next;
        Ok(())
    }

    fn write(&self, name: &str, bytes: &[u8]) -> Result<()> {
        let dir = self.journal.parent().ok_or("data_path")?;
        fs::create_dir_all(dir).map_err(|_| "data_directory")?;
        let tmp = dir.join(format!("{name}.pending"));
        let mut f = fs::File::create(&tmp).map_err(|_| "data_create")?;
        f.write_all(bytes)
            .and_then(|_| f.sync_all())
            .map_err(|_| "data_write")?;
        drop(f);
        fs::rename(tmp, dir.join(name)).map_err(|_| "data_replace")
    }

    fn read_groups(&self) -> Result<Groups> {
        let groups = match fs::read(self.journal.with_file_name("groups.yml")) {
            Ok(bytes) => serde_yaml_ng::from_slice(&bytes).map_err(|_| "invalid_groups")?,
            Err(e) if e.kind() == io::ErrorKind::NotFound => Groups::new(),
            Err(_) => return Err("groups_read"),
        };
        validate_groups(&groups)?;
        Ok(groups)
    }
    pub fn refresh(&mut self) -> Result<()> {
        let new = self.read_groups()?;
        let previous = std::mem::replace(&mut self.groups, new);
        if let Err(e) = self.sync() {
            self.groups = previous;
            return Err(e);
        }
        Ok(())
    }

    // UI and IPC both recheck the selected identity immediately before editing.
    pub fn assign(&mut self, key: &str, name: &str, expected: Option<&Identity>) -> Result<()> {
        let rows = self.rows()?;
        let row = rows
            .iter()
            .find(|r| r.rule.key.as_deref() == Some(key))
            .ok_or("stale_icon")?;
        let id = &row.icon.identity;
        if !row.icon.verified || expected.is_some_and(|e| e != id) || (row.icon.hidden && !self.owned.contains(id)) {
            return Err("unverified_icon");
        }
        if self.read_groups()? != self.groups {
            return Err("groups_changed");
        }
        let mut next = self.groups.clone();
        if name.is_empty() {
            next.remove(key);
        } else {
            next.insert(key.to_owned(), name.into());
        }
        validate_groups(&next)?;
        let text = serde_yaml_ng::to_string(&next).map_err(|_| "groups_encode")?;
        self.write("groups.yml", text.as_bytes())?;
        self.groups = next;
        self.sync()
    }

    pub fn rows(&self) -> Result<Vec<Row>> {
        let icons = shell::scan(&self.owned)?;
        let matches = resolve(icons.iter().map(|i| &i.identity), &self.groups);
        Ok(icons
            .into_iter()
            .zip(matches)
            .map(|(icon, rule)| Row { icon, rule })
            .collect())
    }

    pub fn report(&self) -> Result<Value> {
        let items: Vec<_> = self
            .rows()?
            .into_iter()
            .map(|r| {
                let icon = r.icon;
                let id = &icon.identity;
                json!({"label":icon.label,"path":id.path,"id":id.id,"guid":id.guid,
                "verified":icon.verified,"hidden":icon.hidden,"owned":self.owned.contains(id),
                "key":r.rule.key,"group":r.rule.group,"conflict":r.rule.conflict})
            })
            .collect();
        Ok(json!({"icons":items,"paused":self.paused,"pending":self.owned.len(),"rules":self.groups.len()}))
    }

    fn wanted(&self, r: &Row) -> bool {
        !self.paused && self.settings.fold && r.rule.group.is_some() && r.icon.verified
    }

    pub fn sync(&mut self) -> Result<()> {
        self.reconcile().map(drop)
    }

    // Recheck the committed state in Explorer. Never infer success from NIM_MODIFY alone.
    fn reconcile(&mut self) -> Result<Vec<Row>> {
        let rows = self.rows()?;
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
        // Opening T during the short legacy click lease must not shift the grid.
        let mut rows = self.reconcile()?;
        rows.retain(|r| r.icon.hidden && r.icon.verified && self.owned.contains(&r.icon.identity));
        rows.sort_by(|a, b| a.rule.group.cmp(&b.rule.group));
        Ok(rows)
    }
}
