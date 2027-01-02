use crate::{
    controls::{self, Labels},
    desktop::Desktop,
    service::Session,
    Command, Result, STOPPING,
};
#[path = "editor.rs"]
mod editor;
use editor::View;
use std::{
    path::{Path, PathBuf},
    ptr::null_mut,
    sync::{
        atomic::Ordering,
        mpsc::{Receiver, SyncSender},
    },
};
use windows_sys::Win32::{
    Foundation::*,
    System::Threading::GetCurrentThreadId,
    UI::{HiDpi::*, WindowsAndMessaging::*},
};

pub const REQUEST: u32 = WM_APP + 10;
const BUTTON: u32 = WM_APP + 11;
const PREVIEW: u32 = WM_APP + 12;

unsafe extern "system" fn proc(h: HWND, m: u32, w: WPARAM, l: LPARAM) -> isize {
    match m {
        WM_COMMAND if matches!(w, 1 | 11..=15 | 18) || (w as u16 == 10 && w >> 16 == CBN_SELCHANGE as usize) => {
            PostMessageW(h, BUTTON, w as u16 as usize, 0);
        }
        WM_TIMER if w == controls::PICKING && STOPPING.load(Ordering::Acquire) => {
            let picker = GetLastActivePopup(h);
            if picker != h && GetWindow(picker, GW_OWNER) == h {
                PostMessageW(picker, WM_CLOSE, 0, 0);
            }
        }
        _ => return crate::ui::standard(h, m, w, l),
    }
    1
}

#[derive(Default)]
struct App {
    view: Option<View>,
    labels: Labels,
    startup_error: Option<&'static str>,
}
impl App {
    fn action(&mut self, home: &Path, name: &str) -> Result<()> {
        match name {
            "ui.close" => {
                if let Some(view) = self.view.as_ref() {
                    view.dialog.hide();
                }
                Ok(())
            }
            "settings" => match self.view.as_ref().filter(|v| v.dialog.visible()) {
                Some(v) => {
                    v.dialog.show();
                    Ok(())
                }
                None => {
                    View::load(&mut self.view, home)?;
                    if let (Some(e), Some(view)) = (self.startup_error.take(), &self.view) {
                        view.dialog.set(23, e);
                    }
                    Ok(())
                }
            },
            "identify" => {
                self.labels = Labels::show(&Desktop::open()?.monitors()?)?;
                Ok(())
            }
            "apply" => {
                Session::reapply(home, false)?;
                if let Some(view) = self.view.as_mut().filter(|v| v.dialog.visible()) {
                    if !view.dirty() {
                        View::load(&mut self.view, home)?;
                    } else {
                        view.dialog.set(23, "已应用磁盘配置，草稿未提交。");
                    }
                }
                Ok(())
            }
            _ => Err("未知操作。"),
        }
    }
    fn event(&mut self, home: &Path, m: &MSG) -> Result<()> {
        if m.hwnd.is_null() && m.message == WM_TIMER && m.wParam == self.labels.timer {
            self.labels = Labels::default();
            return Ok(());
        }
        if let Some(view) = self.view.as_mut().filter(|v| v.dialog.visible()) {
            let h = view.dialog.hwnd;
            if m.hwnd == h && m.message == crate::ui::DISMISS {
                view.dialog.hide();
                return controls::preview(h, None);
            }
            if m.hwnd == h && m.message == PREVIEW {
                return view.load_preview();
            }
            if m.hwnd == h && m.message == BUTTON {
                return match m.wParam {
                    11 => self.action(home, "identify"),
                    12 => View::load(&mut self.view, home),
                    1 | 18 => view.save(m.wParam == 1),
                    id => view.update(id),
                };
            }
            if unsafe { crate::ui::input(h, m) } {
                return Ok(());
            }
        }
        unsafe {
            TranslateMessage(m);
            DispatchMessageW(m);
        }
        Ok(())
    }
}
pub fn run(home: PathBuf, start: SyncSender<u32>, rx: Receiver<Command>) -> Result<()> {
    let mut m = MSG::default();
    unsafe {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        PeekMessageW(&mut m, null_mut(), 0, 0, PM_NOREMOVE);
        start.send(GetCurrentThreadId()).map_err(|_| "startup")?;
    }
    let mut app = App {
        startup_error: Session::reapply(&home, true).err(),
        ..Default::default()
    };
    while !STOPPING.load(Ordering::Acquire) && unsafe { GetMessageW(&mut m, null_mut(), 0, 0) } > 0 {
        let result = if m.hwnd.is_null() && m.message == REQUEST {
            let Ok(cmd) = rx.try_recv() else {
                continue;
            };
            if cmd.queued.elapsed().as_secs() >= 4 || STOPPING.load(Ordering::Acquire) {
                continue;
            }
            let result = app.action(&home, &cmd.action);
            let _ = cmd.reply.send(result);
            result
        } else {
            app.event(&home, &m)
        };
        if let (Err(e), Some(v)) = (result, app.view.as_ref().filter(|v| v.dialog.visible())) {
            v.dialog.set(23, e);
        }
    }
    Ok(())
}
