use crate::{
    config::{Config, Settings},
    desktop::{Desktop, Monitor},
    image::Image,
    rotation, Result,
};
use std::path::Path;

pub struct Session {
    pub config: Config,
    pub screens: Vec<Monitor>,
}

impl Session {
    pub fn load(home: &Path) -> Result<Self> {
        Ok(Self {
            config: Config::load(home)?,
            screens: Desktop::open()?.monitors()?,
        })
    }
    pub fn save(&mut self, next: &Settings, apply: bool) -> Result<()> {
        let desktop = Desktop::open()?;
        let now = desktop.monitors()?;
        if !same_screens(&now, &self.screens) {
            return Err("屏幕已变化，请重新读取。");
        }
        self.screens = now;
        let mut changes = self.plan(next, true)?;
        let old = desktop.position()?;
        let turns = rotation::plan(&self.screens, next)?;
        if apply {
            check(old, next, &changes, &self.screens)?;
        }
        self.config.save(next)?;
        if apply {
            // Bind Windows to the durable copy even when the original is deleted.
            let saved = &self.config.settings;
            for (i, file) in &mut changes {
                let path = saved.selected(&self.screens[*i]).ok_or("未找到已保存的图片。")?;
                *file = self.config.resolve(path)?;
            }
            self.commit(&desktop, old, saved, &changes, &turns)?;
            self.screens = desktop.monitors()?;
        }
        Ok(())
    }
    pub fn reapply(home: &Path, startup: bool) -> Result<()> {
        let config = Config::load(home)?;
        if startup && !config.settings.defaults.apply_on_startup {
            return Ok(());
        }
        let desktop = Desktop::open()?;
        let session = Self {
            config,
            screens: desktop.monitors()?,
        };
        let next = &session.config.settings;
        let changes = session.plan(next, false)?;
        let old = desktop.position()?;
        if startup && changes.is_empty() && !session.screens.iter().any(|m| m.online && next.rotation(m).is_some()) {
            return Ok(());
        }
        check(old, next, &changes, &session.screens)?;
        let turns = rotation::plan(&session.screens, next)?;
        session.commit(&desktop, old, next, &changes, &turns)
    }
    fn commit(
        &self,
        desk: &Desktop,
        old: i32,
        next: &Settings,
        changes: &[(usize, String)],
        turns: &[rotation::Change],
    ) -> Result<()> {
        rotation::apply(turns)?;
        let position = if changes.is_empty() {
            old
        } else {
            next.defaults.wallpaper_mode.position(old)
        };
        let result = self.apply_to(desk, old, position, changes);
        if result.is_err() {
            rotation::rollback(turns)?;
        }
        result
    }
    fn plan(&self, next: &Settings, validate_edits: bool) -> Result<Vec<(usize, String)>> {
        let mut out = vec![];
        for (i, m) in self.screens.iter().enumerate() {
            if !m.online && (!validate_edits || self.config.settings.selected(m) == next.selected(m)) {
                continue;
            }
            if let Some(path) = next.selected(m) {
                let file = self.config.resolve(path)?;
                Image::open(&file)?;
                if m.online {
                    out.push((i, file));
                }
            }
        }
        Ok(out)
    }

    fn apply_to(&self, desk: &impl Target, old: i32, position: i32, changes: &[(usize, String)]) -> Result<()> {
        if old != position && !desk.position(position) {
            return Err("设置壁纸布局失败。");
        }
        for (index, (i, file)) in changes.iter().enumerate() {
            if !desk.set(&self.screens[*i].id, file) {
                let mut ok = true;
                for (j, _) in changes[..index].iter().rev() {
                    let m = &self.screens[*j];
                    ok &= desk.set(&m.id, &m.image);
                }
                if old != position {
                    ok &= desk.position(old);
                }
                return Err(if ok {
                    "应用失败，已撤销更改。"
                } else {
                    ROLLBACK
                });
            }
        }
        Ok(())
    }
}
const ROLLBACK: &str = "未完全恢复，请检查桌面。";

fn check(old: i32, next: &Settings, changes: &[(usize, String)], screens: &[Monitor]) -> Result<()> {
    if changes.is_empty() && !screens.iter().any(|m| m.online && next.rotation(m).is_some()) {
        return Err("没有匹配的在线屏幕设置。");
    }
    if !changes.is_empty() && next.defaults.wallpaper_mode.position(old) == 5 {
        return Err("请先将跨屏布局改为填充或适应。");
    }
    Ok(())
}

fn same_screens(a: &[Monitor], b: &[Monitor]) -> bool {
    let key = |m: &Monitor| (m.rect.left, m.rect.top, m.rect.right, m.rect.bottom);
    a.len() == b.len()
        && a.iter().zip(b).all(|(x, y)| {
            x.id == y.id
                && x.online == y.online
                && x.device.key == y.device.key
                && x.device.degrees == y.device.degrees
                && key(x) == key(y)
        })
}

trait Target {
    fn position(&self, layout: i32) -> bool;
    fn set(&self, id: &str, file: &str) -> bool;
}
impl Target for Desktop {
    fn position(&self, layout: i32) -> bool {
        self.set_position(layout)
    }
    fn set(&self, id: &str, file: &str) -> bool {
        self.set(id, file)
    }
}

#[cfg(test)]
#[path = "../test/apply.rs"]
mod tests;
