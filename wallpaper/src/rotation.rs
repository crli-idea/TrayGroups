use crate::{config::Settings, desktop::Monitor, device, Result};
use native_dialog::wide;
use std::ptr::{null, null_mut};
use windows_sys::Win32::Graphics::Gdi::*;

fn mode(name: &str) -> Option<DEVMODEW> {
    let mut m = DEVMODEW {
        dmSize: size_of::<DEVMODEW>() as u16,
        ..Default::default()
    };
    (unsafe { EnumDisplaySettingsW(wide(name).as_ptr(), ENUM_CURRENT_SETTINGS, &mut m) } != 0).then_some(m)
}
fn angle(m: &DEVMODEW) -> u32 {
    unsafe { m.Anonymous1.Anonymous2.dmDisplayOrientation * 90 }
}
pub fn current(name: &str) -> Option<u32> {
    mode(name).as_ref().map(angle)
}
fn rotate(mut m: DEVMODEW, degrees: u32) -> DEVMODEW {
    if angle(&m) % 180 != degrees % 180 {
        std::mem::swap(&mut m.dmPelsWidth, &mut m.dmPelsHeight);
    }
    m.Anonymous1.Anonymous2.dmDisplayOrientation = degrees / 90;
    m.dmFields = DM_DISPLAYORIENTATION | DM_PELSWIDTH | DM_PELSHEIGHT;
    m
}

pub struct Change {
    id: String,
    name: String,
    before: DEVMODEW,
    after: DEVMODEW,
}
impl Change {
    fn set(&self, m: &DEVMODEW, flags: CDS_TYPE) -> bool {
        unsafe {
            ChangeDisplaySettingsExW(wide(&self.name).as_ptr(), m, null_mut(), flags, null()) == DISP_CHANGE_SUCCESSFUL
        }
    }
    fn matches(&self) -> bool {
        device::adapters().get(&self.id) == Some(&self.name)
    }
}
pub fn plan(screens: &[Monitor], settings: &Settings) -> Result<Vec<Change>> {
    let mut result = vec![];
    for m in screens.iter().filter(|m| m.online) {
        let Some(degrees) = settings.rotation(m) else {
            continue;
        };
        let adapter = &m.device.adapter;
        if adapter.is_empty() {
            return Err("此屏无法独立旋转。");
        }
        let before = mode(adapter).ok_or("无法读取当前方向。")?;
        if angle(&before) == degrees {
            continue;
        }
        let change = Change {
            id: m.id.to_ascii_lowercase(),
            name: adapter.clone(),
            before,
            after: rotate(before, degrees),
        };
        if !change.matches() || !change.set(&change.after, CDS_TEST) {
            return Err("当前显示器不支持所选方向。");
        }
        result.push(change);
    }
    Ok(result)
}

pub fn apply(changes: &[Change]) -> Result<()> {
    for (i, c) in changes.iter().enumerate() {
        if !c.matches() || !c.set(&c.after, CDS_UPDATEREGISTRY) {
            rollback(&changes[..i])?;
            return Err("应用方向失败，已撤销先前更改。");
        }
        if current(&c.name) != Some(angle(&c.after)) {
            rollback(&changes[..=i])?;
            return Err("方向未生效，已尝试恢复。");
        }
    }
    Ok(())
}
pub fn rollback(changes: &[Change]) -> Result<()> {
    let mut ok = true;
    for c in changes.iter().rev() {
        ok &= c.matches() && c.set(&c.before, CDS_UPDATEREGISTRY);
    }
    if ok {
        Ok(())
    } else {
        Err("方向恢复不完整，请检查显示设置。")
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn switch_orientation() {
        let m = DEVMODEW {
            dmPelsWidth: 1920,
            dmPelsHeight: 1080,
            ..Default::default()
        };
        let vertical = rotate(m, 90);
        let opposite = rotate(vertical, 270);
        assert_eq!(angle(&opposite), 270);
        assert_eq!((opposite.dmPelsWidth, opposite.dmPelsHeight), (1080, 1920));
        let horizontal = rotate(opposite, 180);
        assert_eq!((horizontal.dmPelsWidth, horizontal.dmPelsHeight), (1920, 1080));
    }
}
