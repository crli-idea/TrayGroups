use crate::{
    identity::Identity,
    session::{Result, Session},
    shell,
};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::IsWindowEnabled;
use windows_sys::Win32::{
    Foundation::*,
    UI::{Shell::NIN_SELECT, WindowsAndMessaging::*},
};

#[derive(Clone, Copy, PartialEq)]
pub enum Action {
    Left,
    Double,
    Right,
}

fn events(action: Action, version: u32) -> Vec<u32> {
    let mut out = vec![WM_MOUSEMOVE];
    if action == Action::Right {
        out.extend([WM_RBUTTONDOWN, WM_RBUTTONUP]);
        if version >= 3 {
            out.push(WM_CONTEXTMENU);
        }
    } else {
        out.extend([WM_LBUTTONDOWN, if version == 4 { NIN_SELECT } else { WM_LBUTTONUP }]);
        if action == Action::Double {
            out.push(WM_LBUTTONDBLCLK);
            if version != 4 {
                out.push(WM_LBUTTONUP);
            }
        }
    }
    out
}

pub struct Anchor(pub HWND);
impl Drop for Anchor {
    fn drop(&mut self) {
        unsafe {
            if !self.0.is_null() && self.0 == shell::overflow() && IsWindowVisible(self.0) != 0 {
                PostMessageW(self.0, WM_KEYDOWN, 27, 1);
            }
        }
    }
}

// Some legacy callbacks query the overflow rectangle before handling a click.
// Only borrow a position for a verified icon that is already in our journal.
fn borrow_position(icon: &shell::Icon) -> Option<Anchor> {
    let id = &icon.identity;
    if icon.version != 0 || id.guid.is_some() || !icon.overflow || shell::locate(id) == S_OK {
        return None;
    }
    unsafe {
        let overflow = shell::overflow();
        let area = shell::notify_area();
        if overflow.is_null() || area.is_null() {
            return None;
        }
        let button = GetDlgItem(area, 1502);
        let visible = IsWindowVisible(overflow) != 0;
        if !visible
            && (button.is_null()
                || shell::owner_pid(button) != shell::owner_pid(overflow)
                || IsWindowEnabled(button) == 0
                || IsWindowVisible(button) == 0)
        {
            return None;
        }
        if !shell::set_hidden(icon, false) {
            return None;
        }
        let mut opened = std::ptr::null_mut();
        if !visible && shell::locate(id) == S_FALSE {
            SendMessageTimeoutW(
                button,
                BM_CLICK,
                0,
                0,
                SMTO_ABORTIFHUNG | SMTO_BLOCK,
                250,
                std::ptr::null_mut(),
            );
            if IsWindowVisible(overflow) != 0 {
                opened = overflow;
            }
        }
        Some(Anchor(opened))
    }
}
pub fn forward(state: &Session, id: &Identity, action: Action, pos: POINT) -> Result<Option<Anchor>> {
    if !state.owned.contains(id) {
        return Err("not_owned");
    }
    let current = || {
        state
            .rows()?
            .into_iter()
            .find(|r| r.icon.identity == *id && r.icon.verified && r.rule.group.is_some())
            .map(|r| r.icon)
            .ok_or("stale_icon")
    };
    let mut icon = current()?;
    if !icon.hidden {
        return Err("not_folded");
    }
    let anchor = borrow_position(&icon);
    if anchor.is_some() {
        icon = current()?;
    }
    if !shell::alive(id) {
        return Err("stale_owner");
    }
    unsafe {
        AllowSetForegroundWindow(id.pid);
    }
    for event in events(action, icon.version) {
        let (w, l) = if icon.version == 4 {
            let xy = pos.x as u16 as usize | ((pos.y as u16 as usize) << 16);
            (xy, (event | (id.id << 16)) as isize)
        } else {
            (id.id as usize, event as isize)
        };
        if unsafe { PostMessageW(id.window as HWND, id.callback, w, l) } == 0 {
            return Err("callback_denied");
        }
    }
    Ok(anchor)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn no_duplicate_activation() {
        assert_eq!(
            events(Action::Double, 4),
            [WM_MOUSEMOVE, WM_LBUTTONDOWN, NIN_SELECT, WM_LBUTTONDBLCLK]
        );
        assert!(!events(Action::Right, 0).contains(&WM_CONTEXTMENU));
        assert_eq!(events(Action::Right, 4).last(), Some(&WM_CONTEXTMENU));
    }
}
