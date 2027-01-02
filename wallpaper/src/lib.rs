#![cfg(all(windows, target_arch = "x86_64"))]
mod config;
mod controls;
mod desktop;
mod device;
mod image;
mod resources;
mod rotation;
mod service;
pub mod ui {
    include!(concat!(env!("OUT_DIR"), "/dialog.rs"));
}
type Result<T> = std::result::Result<T, &'static str>;

#[cfg(test)]
#[path = "../test/service.rs"]
mod tests;
mod window;
use std::sync::atomic::{AtomicBool, Ordering};
use ui::wide;
static STOPPING: AtomicBool = AtomicBool::new(false);
static BROWSING: AtomicBool = AtomicBool::new(false);
use std::{
    sync::{
        mpsc::{self, SyncSender},
        Mutex,
    },
    thread,
    time::Duration,
};
use windows_sys::Win32::UI::WindowsAndMessaging::PostThreadMessageW;

struct Instance {
    tid: u32,
    tx: SyncSender<Command>,
    worker: thread::JoinHandle<Result<()>>,
}
struct Command {
    action: String,
    reply: SyncSender<Result<()>>,
    queued: std::time::Instant,
}
static INSTANCE: Mutex<Option<Instance>> = Mutex::new(None);

fn dispatch(op: u32, text: &str) -> Result<()> {
    let mut slot = INSTANCE.lock().map_err(|_| "busy")?;
    match op {
        1 if slot.is_none() => {
            let (data, _) = text.split_once('\0').ok_or("paths")?;
            let dir = std::path::PathBuf::from(data);
            if !dir.is_absolute() {
                return Err("data");
            }
            STOPPING.store(false, Ordering::Release);
            let (tx, rx) = mpsc::sync_channel(1);
            let (start, ready) = mpsc::sync_channel(1);
            let worker = thread::Builder::new()
                .name("wallpaper".into())
                .spawn(move || window::run(dir, start, rx))
                .map_err(|_| "thread")?;
            let Ok(tid) = ready.recv() else {
                let _ = worker.join();
                return Err("startup");
            };
            *slot = Some(Instance { tid, tx, worker });
            Ok(())
        }
        2 => {
            if BROWSING.load(Ordering::Acquire) {
                return Err("busy");
            }
            let app = slot.as_ref().ok_or("not_started")?;
            let (reply, rx) = mpsc::sync_channel(1);
            app.tx
                .try_send(Command {
                    action: text.into(),
                    queued: std::time::Instant::now(),
                    reply,
                })
                .map_err(|_| "busy")?;
            if unsafe { PostThreadMessageW(app.tid, window::REQUEST, 0, 0) } == 0 {
                return Err("not_ready");
            }
            rx.recv_timeout(Duration::from_secs(4)).map_err(|_| "timeout")?
        }
        3 => {
            STOPPING.store(true, Ordering::Release);
            let app = slot.take().ok_or("not_started")?;
            unsafe {
                PostThreadMessageW(app.tid, window::REQUEST, 0, 0);
            }
            drop(app.tx);
            app.worker.join().map_err(|_| "worker")?
        }
        _ => Err("unsupported"),
    }
}

/// # Safety
/// The caller supplies a borrowed UTF-8 buffer for the duration of this call.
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
