use serde_json::{json, Value};
use std::io::{self, BufRead, Write};

#[cfg(windows)]
mod windows_backend {
    use serde::Deserialize;
    use serde_json::json;
    use std::{
        collections::BTreeSet,
        fs,
        os::windows::ffi::OsStrExt,
        path::{Path, PathBuf},
        ptr::null,
    };
    use windows_sys::Win32::{
        Foundation::{CloseHandle, ERROR_MORE_DATA, INVALID_HANDLE_VALUE},
        System::{
            RestartManager::{
                RmEndSession, RmGetList, RmRegisterResources, RmStartSession, RM_PROCESS_INFO,
            },
            Threading::{
                GetCurrentProcessId, OpenProcess, QueryFullProcessImageNameW, TerminateProcess,
                PROCESS_QUERY_LIMITED_INFORMATION, PROCESS_TERMINATE,
            },
        },
    };

    #[derive(Deserialize, Default)]
    struct Config {
        path: Option<String>,
    }

    fn wide(value: &Path) -> Vec<u16> {
        value.as_os_str().encode_wide().chain([0]).collect()
    }

    fn text(value: &[u16]) -> String {
        let length = value.iter().position(|value| *value == 0).unwrap_or(value.len());
        String::from_utf16_lossy(&value[..length])
    }

    fn collect_files(path: &Path, output: &mut Vec<PathBuf>, depth: usize) {
        if output.len() >= 2048 || depth > 12 {
            return;
        }
        output.push(path.to_path_buf());
        if !path.is_dir() {
            return;
        }
        let Ok(entries) = fs::read_dir(path) else { return };
        for entry in entries.flatten() {
            let child = entry.path();
            let Ok(file_type) = entry.file_type() else { continue };
            if file_type.is_symlink() {
                continue;
            }
            if file_type.is_dir() {
                collect_files(&child, output, depth + 1);
            } else if file_type.is_file() && output.len() < 2048 {
                output.push(child);
            }
        }
    }

    fn process_path(pid: u32) -> Option<String> {
        unsafe {
            let handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid);
            if handle.is_null() || handle == INVALID_HANDLE_VALUE {
                return None;
            }
            let mut buffer = [0u16; 32768];
            let mut length = buffer.len() as u32;
            let result = QueryFullProcessImageNameW(handle, 0, buffer.as_mut_ptr(), &mut length);
            CloseHandle(handle);
            (result != 0).then(|| String::from_utf16_lossy(&buffer[..length as usize]))
        }
    }

    pub fn scan(data: &Path, program: &Path) -> Result<String, &'static str> {
        let config_path = data.join("config.yml");
        let target = if config_path.is_file() {
            let source = fs::read_to_string(&config_path).map_err(|_| "config_read")?;
            let config: Config = serde_yaml_ng::from_str(&source).map_err(|_| "config_invalid")?;
            let path = config.path.ok_or("path_missing")?;
            let path = PathBuf::from(path);
            if path.is_absolute() { path } else { data.join(path) }
        } else {
            program.to_path_buf()
        };
        if !target.exists() {
            return Err("path_missing");
        }

        let mut resources = Vec::new();
        collect_files(&target, &mut resources, 0);
        let wide_resources: Vec<Vec<u16>> = resources.iter().map(|path| wide(path)).collect();
        let pointers: Vec<_> = wide_resources.iter().map(|path| path.as_ptr()).collect();
        let mut session = 0u32;
        let mut key = [0u16; 33];
        let start = unsafe { RmStartSession(&mut session, 0, key.as_mut_ptr()) };
        if start != 0 {
            return Err("restart_manager_start")
        }
        let result = (|| {
            let register = unsafe {
                RmRegisterResources(session, pointers.len() as u32, pointers.as_ptr(), 0, null(), 0, null())
            };
            if register != 0 {
                return Err("restart_manager_register");
            }

            let mut needed = 0u32;
            let mut provided = 0u32;
            let mut reason = 0u32;
            let first = unsafe { RmGetList(session, &mut needed, &mut provided, null::<RM_PROCESS_INFO>() as *mut _, &mut reason) };
            if first != ERROR_MORE_DATA && first != 0 {
                return Err("restart_manager_list");
            }
            if needed == 0 {
                return Ok(json!({"path": target, "processes": []}).to_string());
            }
            let mut entries = vec![RM_PROCESS_INFO::default(); needed as usize];
            provided = needed;
            let list = unsafe { RmGetList(session, &mut needed, &mut provided, entries.as_mut_ptr(), &mut reason) };
            if list != 0 {
                return Err("restart_manager_list");
            }
            let mut seen = BTreeSet::new();
            let processes: Vec<_> = entries
                .into_iter()
                .take(provided as usize)
                .filter_map(|entry| {
                    let pid = entry.Process.dwProcessId;
                    if !seen.insert(pid) { return None; }
                    Some(json!({
                        "pid": pid,
                        "name": text(&entry.strAppName),
                        "path": process_path(pid)
                    }))
                })
                .collect();
            Ok(json!({"path": target, "processes": processes}).to_string())
        })();
        unsafe { RmEndSession(session); }
        result
    }

    pub fn kill(data: &Path, program: &Path) -> Result<String, &'static str> {
        let scanned: serde_json::Value = serde_json::from_str(&scan(data, program)?).map_err(|_| "scan_encode")?;
        let current = unsafe { GetCurrentProcessId() };
        let mut terminated = Vec::new();
        let mut failed = Vec::new();
        if let Some(processes) = scanned.get("processes").and_then(serde_json::Value::as_array) {
            for process in processes {
                let pid = process.get("pid").and_then(serde_json::Value::as_u64).unwrap_or_default() as u32;
                let name = process.get("name").cloned().unwrap_or_default();
                if pid == current {
                    failed.push(json!({"pid": pid, "name": name, "error": "self"}));
                    continue;
                }
                let handle = unsafe { OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, 0, pid) };
                if handle.is_null() || handle == INVALID_HANDLE_VALUE {
                    failed.push(json!({"pid": pid, "name": name, "error": "access_denied_or_exited"}));
                    continue;
                }
                let ok = unsafe { TerminateProcess(handle, 1) } != 0;
                unsafe { CloseHandle(handle); }
                if ok {
                    terminated.push(json!({"pid": pid, "name": name}));
                } else {
                    failed.push(json!({"pid": pid, "name": name, "error": "terminate_failed"}));
                }
            }
        }
        Ok(json!({
            "path": scanned.get("path").cloned().unwrap_or_default(),
            "terminated": terminated,
            "failed": failed
        }).to_string())
    }
}

#[cfg(windows)]
fn plugin_start(data: &str) -> Result<(), &'static str> {
    let (data, program) = data.split_once('\0').ok_or("paths")?;
    std::fs::create_dir_all(data).map_err(|_| "data_directory")?;
    let _ = program;
    Ok(())
}

#[cfg(not(windows))]
fn plugin_start(_: &str) -> Result<(), &'static str> { Ok(()) }

#[cfg(windows)]
fn plugin_scan(data: &str, program: &str) -> Result<String, &'static str> {
    windows_backend::scan(std::path::Path::new(data), std::path::Path::new(program))
}

#[cfg(windows)]
fn plugin_kill(data: &str, program: &str) -> Result<String, &'static str> {
    windows_backend::kill(std::path::Path::new(data), std::path::Path::new(program))
}

#[cfg(not(windows))]
fn plugin_scan(_: &str, _: &str) -> Result<String, &'static str> { Err("unsupported_platform") }

#[cfg(not(windows))]
fn plugin_kill(_: &str, _: &str) -> Result<String, &'static str> { Err("unsupported_platform") }

fn handle(request: &Value, started: &mut Option<(String, String)>) -> Result<(String, bool), &'static str> {
    let operation = request.get("op").and_then(Value::as_str).ok_or("invalid_operation")?;
    match operation {
        "start" => {
            if started.is_some() { return Err("already_started"); }
            let payload = request.get("payload").and_then(Value::as_object).ok_or("invalid_payload")?;
            if payload.get("protocol").and_then(Value::as_u64) != Some(1) { return Err("protocol_mismatch"); }
            let data = payload.get("data").and_then(Value::as_str).ok_or("invalid_data")?;
            let program = payload.get("program").and_then(Value::as_str).ok_or("invalid_program")?;
            plugin_start(&format!("{data}\0{program}"))?;
            *started = Some((data.into(), program.into()));
            Ok((String::new(), false))
        }
        "call" => {
            let Some((data, program)) = started.as_ref() else { return Err("not_started") };
            let action = request.get("payload").and_then(Value::as_object).and_then(|value| value.get("action"))
                .and_then(Value::as_str).ok_or("invalid_action")?;
            match action {
                "scan" => Ok((plugin_scan(data, program)?, false)),
                "kill" => Ok((plugin_kill(data, program)?, false)),
                _ => Err("unsupported"),
            }
        }
        "stop" | "exit" => {
            *started = None;
            Ok((String::new(), true))
        }
        _ => Err("unknown_operation"),
    }
}

fn main() -> io::Result<()> {
    eprintln!("event=startup phase=begin plugin=lockfinder protocol=1");
    let stdin = io::stdin();
    let mut output = io::BufWriter::new(io::stdout().lock());
    let mut started: Option<(String, String)> = None;
    for line in stdin.lock().lines() {
        let line = line?;
        let response = match serde_json::from_str::<Value>(&line) {
            Ok(request) => {
                let id = request.get("id").cloned().unwrap_or(Value::from(0));
                match handle(&request, &mut started) {
                    Ok((result, stop)) => {
                        let response = json!({"id": id, "ok": true, "result": result});
                        serde_json::to_writer(&mut output, &response)?;
                        output.write_all(b"\n")?;
                        output.flush()?;
                        if stop { break; }
                        continue;
                    }
                    Err(error) => json!({"id": id, "ok": false, "error": error}),
                }
            }
            Err(_) => json!({"id": 0, "ok": false, "error": "invalid_request"}),
        };
        serde_json::to_writer(&mut output, &response)?;
        output.write_all(b"\n")?;
        output.flush()?;
    }
    eprintln!("event=shutdown phase=complete plugin=lockfinder");
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn scan_before_start_is_rejected() {
        let mut started = None;
        let request = serde_json::json!({"op": "call", "payload": {"action": "scan"}});
        assert_eq!(handle(&request, &mut started), Err("not_started"));
    }
}
