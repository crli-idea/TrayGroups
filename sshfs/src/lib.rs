#![cfg(all(windows, target_arch = "x86_64"))]
mod config;
mod failure;
mod job;
mod mapping;
#[path = "../layout_resize.rs"]
mod resize;
mod service;
#[path = "../../kit/native/window.rs"]
mod ui;
mod window;

use config::Config;
use service::Watch;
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
use windows_sys::Win32::UI::WindowsAndMessaging::PostThreadMessageW;

type Result<T> = std::result::Result<T, &'static str>;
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
        let home = Path::new(data).parent().filter(|p| p.is_absolute()).ok_or("data")?;
        let cfg = Config::load(home.to_owned())?;
        let (tx, rx) = mpsc::sync_channel(1);
        let (ready, started) = mpsc::sync_channel(1);
        let worker = thread::Builder::new()
            .name("sshfs".into())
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
fn command(service: &mut Watch, view: &mut Option<View>, name: &str) -> Result<()> {
    match name {
        "settings" => {
            if view.is_none() {
                *view = Some(View::new()?);
            }
            if let Some(v) = view {
                v.show(service)
            }
        }
        "check" => {
            service.scan();
            if let Some(v) = view.as_mut().filter(|v| v.visible()) {
                v.status(service)
            }
        }
        _ => return Err("unsupported"),
    }
    Ok(())
}
fn run(cfg: Config, rx: mpsc::Receiver<Request>, ready: SyncSender<u32>) -> Result<()> {
    use windows_sys::Win32::{System::Threading::GetCurrentThreadId, UI::HiDpi::*};
    unsafe {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    let mut service = Watch::new(cfg);
    let mut view: Option<View> = None;
    ready.send(unsafe { GetCurrentThreadId() }).map_err(|_| "startup")?;
    loop {
        let (wait, refresh) = service.tick();
        let request = if let Some(v) = &mut view {
            if v.visible() && refresh {
                v.status(&service)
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
#[no_mangle]
pub unsafe extern "C" fn plughelm_v1(op: u32, data: *const u8, len: usize) -> i32 {
    ui::entry(op, data, len, dispatch)
}
