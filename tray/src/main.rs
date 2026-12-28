#![cfg_attr(not(test), windows_subsystem = "windows")]
#[cfg(not(all(target_os = "windows", target_arch = "x86_64")))]
compile_error!("The toolbar layout requires Windows x64.");
mod click;
mod commands;
mod entry;
mod identity;
mod menu;
mod panel;
mod protocol;
mod registration;
mod session;
mod shell;

use crate::{
    click::{Action, Anchor},
    entry::*,
    identity::Identity,
    session::{Result, Session},
};
use serde_json::json;
use std::{
    env,
    ptr::{null, null_mut},
    time::Duration,
};
use windows_sys::{
    core::w,
    Win32::{
        Foundation::*,
        System::{Com::*, Threading::*},
        UI::{HiDpi::*, Input::KeyboardAndMouse::GetDoubleClickTime, WindowsAndMessaging::*},
    },
};

const REFRESH: usize = 1;
const SINGLE: usize = 2;
const REFOLD: usize = 3;

struct App {
    state: Session,
    entry: Entry,
    revision: Option<u64>,
    inbox: protocol::Inbox,
    last_id: u64,
    instance: String,
    click: Option<(Identity, POINT)>,
    anchor: Option<Anchor>,
    registered: bool,
    suppress_up: bool,
    stop_id: Option<u64>,
}
impl App {
    fn timer(&self, id: usize, ms: u32) -> Result<()> {
        if unsafe { SetTimer(self.entry.hwnd, id, ms, None) } == 0 {
            return Err("timer_failed");
        }
        Ok(())
    }

    fn arm(&mut self) -> Result<()> {
        if !self.registered {
            self.registered = self.entry.register();
        }
        if !self.registered {
            return Err("tray_unavailable");
        }
        self.timer(REFRESH, self.state.settings.interval_seconds * 1000)
    }

    fn forward(&mut self, id: &Identity, action: Action, pos: POINT) -> Result<()> {
        panel::close(self.entry.hwnd);
        self.anchor = None;
        let result = click::forward(&self.state, id, action, pos);
        if self.timer(REFOLD, 1500).is_err() {
            self.state.sync()?;
        }
        self.anchor = result?;
        Ok(())
    }

    fn mouse(&mut self, msg: u32, l: isize) -> Result<()> {
        if self.suppress_up && msg == WM_LBUTTONUP {
            self.suppress_up = false;
            return Ok(());
        }
        let Some(id) = panel::hit(l) else {
            return Ok(());
        };
        let pos = panel::cursor();
        if msg == WM_LBUTTONUP {
            self.click = Some((id, pos));
            self.timer(SINGLE, unsafe { GetDoubleClickTime() })?;
        } else {
            self.click = None;
            self.suppress_up = msg == WM_LBUTTONDBLCLK;
            self.forward(
                &id,
                if self.suppress_up {
                    Action::Double
                } else {
                    Action::Right
                },
                pos,
            )?;
        }
        Ok(())
    }

    fn tick(&mut self, w: usize) -> Result<()> {
        if w != REFRESH {
            unsafe {
                KillTimer(self.entry.hwnd, w);
            }
        }
        match w {
            SINGLE => {
                if let Some((id, pos)) = self.click.take() {
                    self.forward(&id, Action::Left, pos)?;
                }
            }
            REFOLD => {
                self.anchor = None;
                self.state.sync()?;
            }
            REFRESH if self.revision.is_some() => {
                if !self.registered {
                    self.arm()?;
                }
                if self.anchor.is_none() {
                    self.state.sync()?;
                }
            }
            _ => (),
        }
        Ok(())
    }

    fn handle(&mut self, m: &MSG) -> Result<bool> {
        let h = self.entry.hwnd;
        match m.message {
            EXIT | WM_QUIT => return Ok(true),
            INBOX => return self.command(),
            HIDE => {
                self.click = None;
                panel::close(h);
            }
            WM_TIMER => self.tick(m.wParam)?,
            WM_KEYDOWN if m.wParam == 13 && self.revision.is_some() => panel::apply(h, &mut self.state)?,
            WM_KEYDOWN if m.wParam == 27 => panel::close(h),
            TOGGLE_PANEL | OPEN_MENU if self.revision.is_none() => (),
            OPEN_MENU => return entry::menu(h, &mut self.state),
            TOGGLE_PANEL => {
                self.anchor = None;
                self.suppress_up = false;
                if unsafe { IsWindowVisible(h) } != 0 {
                    panel::close(h);
                } else {
                    panel::open(h, self.state.panel()?);
                }
            }
            WM_LBUTTONUP | WM_LBUTTONDBLCLK | WM_RBUTTONUP => self.mouse(m.message, m.lParam)?,
            WM_MOUSEWHEEL => panel::scroll(h, m.wParam),
            RESTART if self.revision.is_some() => {
                self.registered = false;
                self.arm()?;
                self.state.sync()?;
            }
            _ => unsafe {
                TranslateMessage(m);
                DispatchMessageW(m);
            },
        }
        Ok(false)
    }
    fn run(&mut self) -> Result<()> {
        let mut msg = MSG::default();
        while unsafe { GetMessageW(&mut msg, null_mut(), 0, 0) } > 0 {
            match self.handle(&msg) {
                Ok(true) => break,
                Ok(false) => (),
                Err(e) => eprintln!("tray: {e}"),
            }
        }
        Ok(())
    }
}

fn launch() -> Result<()> {
    if env::args_os().nth(1).as_deref() != Some(std::ffi::OsStr::new("--managed")) {
        return Err("manager_required");
    }
    let (instance, last_id) = protocol::hello()?;
    let single = shell::Handle(unsafe { CreateMutexW(null(), 0, w!("Local\\TrayGroups.RustBase.Tray")) });
    if single.0.is_null() || unsafe { GetLastError() } == ERROR_ALREADY_EXISTS {
        return Err("already_running");
    }
    // The public layout is ROOT/plugins/ID/entry. Keep state outside the replaceable package.
    let exe = env::current_exe().map_err(|_| "location")?;
    let root = exe.ancestors().nth(3).ok_or("location")?;
    let state = Session::load(root.join("data/tray"))?;
    let entry = Entry::new()?;
    let inbox = protocol::listen(entry.hwnd);
    let mut app = App {
        state,
        entry,
        inbox,
        instance,
        last_id,
        revision: None,
        click: None,
        anchor: None,
        registered: false,
        suppress_up: false,
        stop_id: None,
    };
    let result = app.run();
    app.anchor = None;
    let mut restored = Ok(());
    if app.registered || app.revision.is_some() {
        restored = app.state.restore();
        for _ in 0..4 {
            if restored.is_ok() {
                break;
            }
            std::thread::sleep(Duration::from_millis(150));
            restored = app.state.restore();
        }
    }
    if let Some(id) = app.stop_id {
        protocol::reply(id, &app.instance, restored.map(|_| json!({"stopped":true})));
    }
    restored.and(result)
}

fn main() -> std::process::ExitCode {
    unsafe {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    let initialized = unsafe { CoInitializeEx(null_mut(), COINIT_APARTMENTTHREADED as u32) } >= 0;
    let result = launch();
    if initialized {
        unsafe {
            CoUninitialize();
        }
    }
    match result {
        Ok(()) => std::process::ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("tray: {e}");
            std::process::ExitCode::FAILURE
        }
    }
}
