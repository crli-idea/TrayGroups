#![cfg(all(windows, target_arch = "x86_64"))]
mod config;
mod controls;
mod desktop;
mod device;
mod image;
#[path = "../layout_resize.rs"]
mod resize;
mod resources;
mod rotation;
mod service;
#[path = "../../kit/native/window.rs"]
mod ui;
type Result<T> = std::result::Result<T, &'static str>;

#[cfg(test)]
#[path = "../test/service.rs"]
mod tests;
mod window;
use std::sync::atomic::{AtomicBool, Ordering};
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
            let dir = std::path::Path::new(text)
                .parent()
                .filter(|p| p.is_absolute())
                .ok_or("data")?
                .to_owned();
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
#[no_mangle]
pub unsafe extern "C" fn plughelm_v1(op: u32, data: *const u8, len: usize) -> i32 {
    ui::entry(op, data, len, dispatch)
}
