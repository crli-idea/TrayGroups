use serde_json::{json, Value};
use std::io::{self, BufRead, Write};

#[cfg(windows)]
fn plugin_start(data: &str) -> Result<(), &'static str> {
    tray_manager::process_start(data)
}
#[cfg(not(windows))]
fn plugin_start(_: &str) -> Result<(), &'static str> {
    Ok(())
}

#[cfg(windows)]
fn plugin_call(action: &str) -> Result<(), &'static str> {
    tray_manager::process_call(action)
}
#[cfg(not(windows))]
fn plugin_call(action: &str) -> Result<(), &'static str> {
    matches!(
        action,
        "groups" | "settings" | "refresh" | "restore" | "resume" | "ui.open" | "ui.close"
    )
    .then_some(())
    .ok_or("unsupported")
}

#[cfg(windows)]
fn plugin_stop() -> Result<(), &'static str> {
    tray_manager::process_stop()
}
#[cfg(not(windows))]
fn plugin_stop() -> Result<(), &'static str> {
    Ok(())
}

fn handle(request: &Value, started: &mut bool) -> Result<(String, bool), &'static str> {
    let operation = request.get("op").and_then(Value::as_str).ok_or("invalid_operation")?;
    match operation {
        "start" => {
            if *started {
                return Err("already_started");
            }
            let body = request
                .get("payload")
                .and_then(Value::as_object)
                .ok_or("invalid_payload")?;
            if body.get("protocol").and_then(Value::as_u64) != Some(1) {
                return Err("protocol_mismatch");
            }
            let data = body.get("data").and_then(Value::as_str).ok_or("invalid_data")?;
            let program = body.get("program").and_then(Value::as_str).ok_or("invalid_program")?;
            plugin_start(&format!("{data}\0{program}"))?;
            *started = true;
            Ok((String::new(), false))
        }
        "call" => {
            if !*started {
                return Err("not_started");
            }
            let action = request
                .get("payload")
                .and_then(Value::as_object)
                .and_then(|p| p.get("action"))
                .and_then(Value::as_str)
                .ok_or("invalid_action")?;
            plugin_call(action)?;
            Ok((String::new(), false))
        }
        "stop" | "exit" => {
            if *started {
                plugin_stop()?;
                *started = false;
            }
            Ok((String::new(), true))
        }
        _ => Err("unknown_operation"),
    }
}

fn main() -> io::Result<()> {
    eprintln!("event=startup phase=begin plugin=tray-manager protocol=1");
    let stdin = io::stdin();
    let mut output = io::BufWriter::new(io::stdout().lock());
    let mut started = false;
    for line in stdin.lock().lines() {
        let line = line?;
        let response = if line.len() > 65536 {
            json!({"id": 0, "ok": false, "error": "request_too_large"})
        } else {
            match serde_json::from_str::<Value>(&line) {
                Ok(request) => {
                    let id = request.get("id").cloned().unwrap_or(Value::from(0));
                    match handle(&request, &mut started) {
                        Ok((result, stop)) => {
                            let response = json!({"id": id, "ok": true, "result": result});
                            serde_json::to_writer(&mut output, &response)?;
                            output.write_all(b"\n")?;
                            output.flush()?;
                            if stop {
                                break;
                            }
                            continue;
                        }
                        Err(error) => json!({"id": id, "ok": false, "error": error}),
                    }
                }
                Err(_) => json!({"id": 0, "ok": false, "error": "invalid_request"}),
            }
        };
        serde_json::to_writer(&mut output, &response)?;
        output.write_all(b"\n")?;
        output.flush()?;
    }
    if started {
        let _ = plugin_stop();
    }
    eprintln!("event=shutdown phase=complete plugin=tray-manager");
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn call_before_start_is_rejected() {
        let mut started = false;
        let request = serde_json::json!({"op": "call", "payload": {"action": "groups"}});
        assert_eq!(handle(&request, &mut started), Err("not_started"));
    }
}
