#![cfg(all(windows, target_arch = "x86_64"))]
mod click;
mod config;
mod display;
mod editor;
mod identity;
mod panel;
mod registration;
mod session;
mod shell;
pub mod ui {
    include!(concat!(env!("OUT_DIR"), "/dialog.rs"));
}
mod window;

use session::Result;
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
            let (tx, rx) = mpsc::sync_channel(1);
            let (start, ready) = mpsc::sync_channel(1);
            let worker = thread::Builder::new()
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
            let app = slot.as_ref().ok_or("not_started")?;
            let (reply, rx) = mpsc::sync_channel(1);
            app.tx
                .try_send(Command {
                    action: text.into(),
                    reply,
                })
                .map_err(|_| "busy")?;
            if unsafe { PostThreadMessageW(app.tid, window::REQUEST, 0, 0) } == 0 {
                return Err("not_ready");
            }
            rx.recv_timeout(Duration::from_secs(4)).map_err(|_| "timeout")?
        }
        3 => {
            let app = slot.take().ok_or("not_started")?;
            unsafe {
                PostThreadMessageW(app.tid, window::STOP, 0, 0);
            }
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

#[cfg(test)]
#[path = "../test/display.rs"]
mod display_tests;
