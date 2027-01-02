use crate::{
    click::{self, Action, Anchor},
    editor,
    identity::Identity,
    panel,
    session::{Result, Session},
    shell, Command,
};
use std::{
    path::PathBuf,
    ptr::{null, null_mut},
    sync::mpsc::{Receiver, SyncSender},
    time::Duration,
};
use windows_sys::{
    core::w,
    Win32::{
        Foundation::*,
        System::{Com::*, LibraryLoader::GetModuleHandleW, Threading::*},
        UI::{
            HiDpi::*,
            Input::KeyboardAndMouse::{GetDoubleClickTime, TrackMouseEvent, TME_LEAVE, TRACKMOUSEEVENT},
            WindowsAndMessaging::*,
        },
    },
};

pub const REQUEST: u32 = WM_APP + 40;
pub const STOP: u32 = WM_APP + 41;
const HIDE: u32 = WM_APP + 42;
const REFRESH: usize = 1;
const SINGLE: usize = 2;
const REFOLD: usize = 3;

unsafe extern "system" fn panel_proc(h: HWND, msg: u32, w: usize, l: isize) -> isize {
    match msg {
        WM_PAINT => panel::paint(h),
        WM_MOUSEMOVE => {
            TrackMouseEvent(&mut TRACKMOUSEEVENT {
                cbSize: std::mem::size_of::<TRACKMOUSEEVENT>() as u32,
                dwFlags: TME_LEAVE,
                hwndTrack: h,
                dwHoverTime: 0,
            });
            panel::hover(h, Some(l));
        }
        windows_sys::Win32::UI::Controls::WM_MOUSELEAVE => panel::hover(h, None),

        WM_ACTIVATE if w as u16 == 0 => {
            PostMessageW(h, HIDE, 0, 0);
        }
        WM_CLOSE => {
            PostMessageW(h, HIDE, 0, 0);
        }
        _ => return DefWindowProcW(h, msg, w, l),
    }
    0
}

// Only the system event receiver lives for the whole session. It never owns UI state.
unsafe extern "system" fn events(h: HWND, msg: u32, w: usize, l: isize) -> isize {
    match msg {
        WM_QUERYENDSESSION => return 1,
        WM_ENDSESSION if w != 0 => {
            PostThreadMessageW(GetCurrentThreadId(), STOP, 0, 0);
        }
        WM_CLOSE => (),
        _ => return DefWindowProcW(h, msg, w, l),
    }
    0
}

struct App {
    events: Window,
    popup: Option<Window>,
    state: Session,
    editor: Option<editor::Editor>,
    click: Option<(Identity, POINT)>,
    anchor: Option<Anchor>,
    suppress_up: bool,
}
impl App {
    fn timer(&self, id: usize, ms: u32) -> Result<()> {
        if unsafe { SetTimer(self.events.hwnd, id, ms, None) } == 0 {
            return Err("timer_failed");
        }
        Ok(())
    }
    fn forward(&mut self, id: &Identity, action: Action, pos: POINT) -> Result<()> {
        self.hide();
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

    fn hide(&mut self) {
        if let Some(win) = self.popup.take() {
            panel::close(win.hwnd);
        }
    }
    fn show(&mut self) -> Result<()> {
        self.anchor = None;
        self.hide();
        self.suppress_up = false;
        let rows = self.state.panel()?;
        shell::dismiss_overflow()?;
        let win = unsafe { Window::new(w!("TrayGroups.Panel"), Some(panel_proc), CS_DBLCLKS | CS_DROPSHADOW)? };
        panel::open(win.hwnd, rows);
        self.popup = Some(win);
        Ok(())
    }
    fn action(&mut self, name: &str) -> Result<()> {
        if name == "ui.close" {
            self.hide();
            if let Some(editor) = self.editor.as_ref() {
                editor.dialog.hide();
            }
            return Ok(());
        }
        if name == "groups" {
            return self.show();
        }
        self.anchor = None;
        self.hide();
        if name == "settings" {
            let editor = match &mut self.editor {
                Some(editor) => editor,
                None => self.editor.insert(unsafe { editor::Editor::new()? }),
            };
            if !editor.dialog.visible() {
                editor.fill(&mut self.state)?;
            }
            editor.dialog.show();
        } else {
            self.state.action(name)?;
            if let Some(editor) = self.editor.as_mut().filter(|e| e.dialog.visible()) {
                editor.fill(&mut self.state)?;
            }
        }
        Ok(())
    }
    fn handle(&mut self, m: &MSG) -> Result<()> {
        let h = self.events.hwnd;
        let grid = self.popup.as_ref().is_some_and(|win| win.hwnd == m.hwnd);
        let form = self
            .editor
            .as_mut()
            .filter(|e| e.dialog.hwnd == m.hwnd && e.dialog.visible());
        match (m.message, form) {
            (crate::ui::DISMISS, Some(editor)) => editor.dialog.hide(),
            (editor::BUTTON, Some(editor)) => match m.wParam {
                editor::SAVE | editor::CLEAR => editor.save(&mut self.state, m.wParam == editor::CLEAR)?,
                editor::PAUSE => self.action(if self.state.paused { "resume" } else { "restore" })?,
                editor::SHOW => self.show()?,
                editor::REFRESH => self.action("refresh")?,
                _ => (),
            },
            (HIDE, _) if grid => self.hide(),
            (WM_TIMER, _) if m.hwnd == h => {
                if m.wParam != REFRESH {
                    unsafe {
                        KillTimer(h, m.wParam);
                    }
                }
                match m.wParam {
                    SINGLE => {
                        if let Some((id, pos)) = self.click.take() {
                            self.forward(&id, Action::Left, pos)?
                        }
                    }
                    REFOLD => {
                        self.anchor = None;
                        self.state.sync()?;
                    }
                    REFRESH if !self.state.paused && self.anchor.is_none() => self.state.sync()?,
                    _ => (),
                }
            }
            (WM_LBUTTONUP | WM_LBUTTONDBLCLK | WM_RBUTTONUP, _) if grid => self.mouse(m.message, m.lParam)?,
            (WM_MOUSEWHEEL, _) if grid => panel::scroll(m.hwnd, m.wParam),
            (WM_KEYDOWN, _) if m.wParam == 27 && grid => self.hide(),
            _ => unsafe {
                if !self
                    .editor
                    .as_ref()
                    .is_some_and(|e| e.dialog.visible() && crate::ui::input(e.dialog.hwnd, m))
                {
                    TranslateMessage(m);
                    DispatchMessageW(m);
                }
            },
        }
        Ok(())
    }

    fn serve(&mut self, start: SyncSender<u32>, rx: Receiver<Command>) -> Result<()> {
        self.state.initialize()?;
        self.timer(REFRESH, crate::session::SYNC_PERIOD.as_millis() as u32)?;
        start.send(unsafe { GetCurrentThreadId() }).map_err(|_| "cancelled")?;
        let mut msg = MSG::default();
        while unsafe { GetMessageW(&mut msg, null_mut(), 0, 0) } > 0 {
            if msg.message == STOP && msg.hwnd.is_null() {
                break;
            }
            if msg.message == REQUEST && msg.hwnd.is_null() {
                if let Ok(cmd) = rx.try_recv() {
                    let _ = cmd.reply.send(self.action(&cmd.action));
                }
            } else if let Err(reason) = self.handle(&msg) {
                let error = match reason {
                    "empty_group" => "请填写组名，或点击取消分组。",
                    "groups_changed" => "分组文件已变化，请先刷新。",
                    "visibility_unconfirmed" => "部分图标未确认状态，请刷新后重试。",
                    _ => "图标已变化或操作未完成，请刷新后重试。",
                };
                if let Some(editor) = self.editor.as_ref().filter(|e| e.dialog.visible()) {
                    editor.dialog.set(16, error);
                }
            }
        }
        Ok(())
    }
}

pub fn run(dir: PathBuf, start: SyncSender<u32>, rx: Receiver<Command>) -> Result<()> {
    unsafe {
        let single = shell::Handle(CreateMutexW(null(), 0, w!("Local\\TrayGroups.IconManager")));
        if single.0.is_null() || GetLastError() == ERROR_ALREADY_EXISTS {
            return Err("already_running");
        }
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if CoInitializeEx(null_mut(), COINIT_APARTMENTTHREADED as u32) < 0 {
            return Err("com");
        }
        let result = initialize(dir, start, rx);
        CoUninitialize();
        result
    }
}

unsafe fn initialize(dir: PathBuf, start: SyncSender<u32>, rx: Receiver<Command>) -> Result<()> {
    let state = Session::load(dir)?;
    let mut app = App {
        events: Window::new(w!("TrayGroups.Events"), Some(events), 0)?,
        popup: None,
        editor: None,
        state,
        click: None,
        anchor: None,
        suppress_up: false,
    };
    let result = app.serve(start, rx);
    app.anchor = None;
    app.editor = None;
    app.hide();
    let mut restore = app.state.restore();
    for _ in 0..4 {
        if restore.is_ok() {
            break;
        }
        std::thread::sleep(Duration::from_millis(150));
        restore = app.state.restore();
    }
    restore.and(result)
}

struct Window {
    hwnd: HWND,
    class: *const u16,
    module: HINSTANCE,
}
impl Window {
    unsafe fn new(class: *const u16, proc: WNDPROC, style: u32) -> Result<Self> {
        let module = GetModuleHandleW(null());
        let wc = WNDCLASSW {
            style,
            lpfnWndProc: proc,
            hInstance: module,
            hCursor: LoadCursorW(null_mut(), IDC_ARROW),
            lpszClassName: class,
            ..Default::default()
        };
        if RegisterClassW(&wc) == 0 {
            return Err("window_class");
        }
        let hwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            class,
            null(),
            WS_POPUP,
            0,
            0,
            0,
            0,
            null_mut(),
            null_mut(),
            module,
            null(),
        );
        if hwnd.is_null() {
            UnregisterClassW(class, module);
            return Err("window");
        }
        Ok(Self { hwnd, class, module })
    }
}
impl Drop for Window {
    fn drop(&mut self) {
        unsafe {
            DestroyWindow(self.hwnd);
            UnregisterClassW(self.class, self.module);
        }
    }
}
