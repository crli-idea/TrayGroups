use crate::{entry::INBOX, identity::Settings, session::Result};
use serde::Deserialize;
use serde_json::{json, Value};
use std::{
    io::{self, BufRead, Read, Write},
    sync::mpsc::{self, Receiver},
    thread,
    time::Instant,
};
use windows_sys::Win32::{Foundation::HWND, UI::WindowsAndMessaging::PostMessageW};

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Request {
    pub id: u64,
    pub instance: String,
    pub method: String,
    pub params: Value,
    pub timeout_ms: u64,
}
pub fn reply(id: u64, instance: &str, result: Result<Value>) -> bool {
    let data = match result {
        Ok(result) => json!({"id":id,"instance":instance,"result":result}),
        Err(error) => json!({"id":id,"instance":instance,"error":error}),
    };
    let mut buf = data.to_string();
    if buf.len() >= 65536 {
        buf = json!({"id":id,"instance":instance,"error":"response_too_large"}).to_string();
    }
    buf.push('\n');
    let mut out = io::stdout().lock();
    out.write_all(buf.as_bytes()).and_then(|_| out.flush()).is_ok()
}

fn read() -> Result<Option<Request>> {
    let mut buf = Vec::new();
    let n = io::stdin()
        .lock()
        .take(65537)
        .read_until(b'\n', &mut buf)
        .map_err(|_| "input")?;
    if n == 0 {
        return Ok(None);
    }
    if n > 65536 || buf.last() != Some(&b'\n') {
        return Err("frame");
    }
    let request: Request = serde_json::from_slice(&buf).map_err(|_| "invalid_request")?;
    if request.id == 0
        || !(1..=5000).contains(&request.timeout_ms)
        || request.instance.is_empty()
        || request.instance.len() > 64
    {
        return Err("invalid_instance");
    }
    Ok(Some(request))
}
pub fn hello() -> Result<(String, u64)> {
    let r = read()?.ok_or("missing_hello")?;
    let p = r.params;
    if r.method != "hello" || p["protocol"] != 1 || p["plugin"] != "tray" || p["version"] != env!("CARGO_PKG_VERSION") {
        reply(r.id, &r.instance, Err("incompatible"));
        return Err("incompatible");
    }
    if !reply(
        r.id,
        &r.instance,
        Ok(json!({"protocol":1,"plugin":"tray","version":env!("CARGO_PKG_VERSION")})),
    ) {
        return Err("disconnected");
    }
    Ok((r.instance, r.id))
}

pub type Inbox = Receiver<(Instant, Request)>;
pub fn listen(h: HWND) -> Inbox {
    let (tx, rx) = mpsc::sync_channel(8);
    let hwnd = h as usize;
    thread::spawn(move || {
        while let Ok(Some(request)) = read() {
            if tx.send((Instant::now(), request)).is_err() {
                return;
            }
            if unsafe { PostMessageW(hwnd as HWND, INBOX, 0, 0) } == 0 {
                return;
            }
        }
        drop(tx);
        unsafe {
            PostMessageW(hwnd as HWND, INBOX, 0, 0);
        }
    });
    rx
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Apply {
    pub revision: u64,
    pub settings: Settings,
}

pub fn settings(r: &Request) -> Result<Apply> {
    let data: Apply = serde_json::from_value(r.params.clone()).map_err(|_| "invalid_settings")?;
    data.settings.validate()?;
    Ok(data)
}
