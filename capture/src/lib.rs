#![cfg(all(windows, target_arch = "x86_64"))]
mod desktop;
mod schedule;
mod service;
mod settings;
pub mod ui {
    include!(concat!(env!("OUT_DIR"), "/dialog.rs"));
}
mod window;

use service::{Action, Capture};
use settings::Config;
use std::{
    path::Path,
    sync::{
        mpsc::{self, SyncSender},
        Mutex,
    },
    thread,
    time::Duration,
};
use window::View;
use windows_sys::Win32::{
    Foundation::SYSTEMTIME, System::SystemInformation::GetLocalTime, UI::WindowsAndMessaging::PostThreadMessageW,
};

type Result<T> = std::result::Result<T, &'static str>;
fn now() -> SYSTEMTIME {
    let mut time = SYSTEMTIME::default();
    unsafe { GetLocalTime(&mut time) };
    time
}

struct Request {
    action: String,
    reply: SyncSender<Result<()>>,
}
struct Instance {
    thread: u32,
    tx: SyncSender<Request>,
    worker: thread::JoinHandle<Result<()>>,
}
static INSTANCE: Mutex<Option<Instance>> = Mutex::new(None);

impl Instance {
    fn start(data: &str) -> Result<Self> {
        let (data, program) = data.split_once('\0').ok_or("paths")?;
        let home = Path::new(data);
        if !home.is_absolute() || !Path::new(program).is_absolute() {
            return Err("paths");
        }
        let cfg = Config::load(home.to_owned())?;
        let (tx, rx) = mpsc::sync_channel(1);
        let (ready, started) = mpsc::sync_channel(1);
        let worker = thread::Builder::new()
            .name("capture".into())
            .spawn(move || run(cfg, rx, ready))
            .map_err(|_| "thread")?;
        match started.recv() {
            Ok(thread) => Ok(Self { thread, tx, worker }),
            Err(_) => {
                let _ = worker.join();
                Err("start")
            }
        }
    }
    fn invoke(&self, action: &str) -> Result<()> {
        let (reply, rx) = mpsc::sync_channel(1);
        self.tx
            .try_send(Request {
                action: action.into(),
                reply,
            })
            .map_err(|_| "busy")?;
        unsafe { PostThreadMessageW(self.thread, window::WAKE, 0, 0) };
        rx.recv_timeout(Duration::from_secs(4)).map_err(|_| "timeout")?
    }
    fn stop(self) -> Result<()> {
        drop(self.tx);
        unsafe { PostThreadMessageW(self.thread, window::WAKE, 0, 0) };
        self.worker.join().map_err(|_| "worker")?
    }
}
fn command(service: &mut Capture, view: &mut Option<View>, name: &str) -> Result<()> {
    let action = match name {
        "settings" => {
            if view.is_none() {
                *view = Some(View::new()?);
            }
            if let Some(v) = view {
                v.show(service);
            }
            return Ok(());
        }
        "ui.close" => {
            if let Some(v) = view {
                v.close();
            }
            return Ok(());
        }
        "now" => Action::Now,
        "open" => Action::Open,
        "pause" | "resume" => Action::Enable(name == "resume"),
        "reload" => Action::Reload,
        _ => return Err("unsupported"),
    };
    match view {
        Some(v) if v.visible() => v.apply(service, action),
        _ => service.execute(action),
    }
}

fn run(cfg: Config, rx: mpsc::Receiver<Request>, ready: SyncSender<u32>) -> Result<()> {
    use windows_sys::Win32::{System::Threading::GetCurrentThreadId, UI::HiDpi::*};
    unsafe {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    let mut service = Capture::new(cfg);
    let mut view: Option<View> = None;
    ready.send(unsafe { GetCurrentThreadId() }).map_err(|_| "startup")?;
    loop {
        let previous = service.next();
        let wait = service.tick(now());
        let request = if let Some(v) = &view {
            if previous != service.next() && v.visible() {
                v.status(&service);
            }
            match rx.try_recv() {
                Ok(req) => req,
                Err(mpsc::TryRecvError::Disconnected) => break,
                Err(mpsc::TryRecvError::Empty) => {
                    v.pump(&mut service, wait)?;
                    continue;
                }
            }
        } else {
            // With no view there is no window or Win32 message pump to drive the clock.
            match rx.recv_timeout(wait) {
                Ok(req) => req,
                Err(mpsc::RecvTimeoutError::Disconnected) => break,
                Err(mpsc::RecvTimeoutError::Timeout) => continue,
            }
        };
        let _ = request.reply.send(command(&mut service, &mut view, &request.action));
    }
    Ok(())
}

fn dispatch(op: u32, text: &str) -> Result<()> {
    let mut slot = INSTANCE.lock().map_err(|_| "busy")?;
    match op {
        1 if slot.is_none() => {
            *slot = Some(Instance::start(text)?);
            Ok(())
        }
        2 => slot.as_ref().ok_or("stopped")?.invoke(text),
        3 => slot.take().ok_or("stopped")?.stop(),
        _ => Err("unsupported"),
    }
}

/// # Safety
/// Runtime owns the UTF-8 buffer and keeps it valid for this synchronous call.
#[cfg(windows)]
pub fn process_start(data: &str) -> std::result::Result<(), &'static str> {
    dispatch(1, data)
}

#[cfg(windows)]
pub fn process_call(action: &str) -> std::result::Result<(), &'static str> {
    match action {
        "ui.open" => dispatch(2, "settings"),
        "ui.close" => dispatch(2, "ui.close"),
        action => dispatch(2, action),
    }
}

#[cfg(windows)]
pub fn process_stop() -> std::result::Result<(), &'static str> {
    dispatch(3, "")
}
