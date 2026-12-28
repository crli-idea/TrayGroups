use crate::source;
use group_kit::{Host, Result, Value};
use std::{
    fs,
    os::windows::process::CommandExt,
    path::{Path, PathBuf},
    process::{Command, Stdio},
    thread::sleep,
    time::{Duration, SystemTime, UNIX_EPOCH},
};

pub fn data(host: &Host) -> PathBuf {
    host.0.join("data/update")
}
fn rename(a: &Path, b: &Path) -> Result<()> {
    fs::rename(a, b).map_err(|e| e.to_string())
}
fn restore(host: &Host, id: &str, running: bool) -> Result<()> {
    host.get("refresh", "")?;
    let status = host.get("status", id)?;
    if !status["installed"].is_object() {
        return Err("invalid_installation".into());
    }
    if running && host.get("start", id)?["ready"] != true {
        return Err("start_failed".into());
    }
    Ok(())
}
fn replace(host: &Host, id: &str, incoming: Option<&Path>, previous: &Path, failed: &Path) -> Result<()> {
    let dest = host.0.join("plugins").join(id);
    let had = dest.exists();
    if had
        && (source::manifest(&dest)?["id"] != id
            || dest
                .symlink_metadata()
                .map_err(|_| "metadata")?
                .file_type()
                .is_symlink())
    {
        return Err("wrong_target".into());
    }
    let status = host.get("status", id)?;
    if status["unavailable"] == "duplicate_id" || status["state"] == "busy" {
        return Err("target_busy_or_ambiguous".into());
    }
    let running = status["state"] == "ready";
    if had {
        host.get("stop", id)?;
        if let Err(e) = rename(&dest, previous) {
            restore(host, id, running)?;
            return Err(e);
        }
    }
    let result = match incoming {
        Some(next) => rename(next, &dest).and_then(|_| restore(host, id, running)),
        None => host.get("refresh", "").map(drop),
    };
    if let Err(e) = result {
        if dest.exists() {
            host.get("stop", id)?;
            rename(&dest, failed)?
        }
        if had {
            rename(previous, &dest)?;
            restore(host, id, running)?
        } else {
            host.get("refresh", "")?;
        }
        return Err(format!("已回滚: {e}"));
    }
    Ok(())
}
pub fn apply(host: &Host, id: &str, op: &str, policy: &Value, index: &Value) -> Result<String> {
    if !group_kit::groups::valid(id) || !source::safe(id) {
        return Err("invalid_target".into());
    }
    let is_core = id == "manager";
    let is_self = id == "update";
    let dest = if is_core {
        host.0.join("plughelm.exe")
    } else {
        host.0.join("plugins").join(id)
    };
    if op == "install" && dest.exists() {
        return Err("already_installed".into());
    }
    if op != "install" && op != "rollback" && !dest.exists() {
        return Err("not_installed".into());
    }
    let storage = data(host).join("packages").join(id);
    let stamp = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_err(|_| "clock")?
        .as_nanos();
    let job = storage.join(stamp.to_string());
    fs::create_dir_all(&job).map_err(|e| e.to_string())?;
    let prev = job.join("previous");
    let stage = job.join("stage");
    let path = match op {
        "rollback" => Some(backup(&storage)?),
        "remove" if !is_core && !is_self => None,
        "install" | "apply" => {
            source::prepare(policy, index, &stage)?;
            Some(stage)
        }
        _ => return Err("unsupported".into()),
    };
    if is_core || is_self {
        let info = host.get("info", "")?;
        if info["daemon"] != true {
            return Err("需要 daemon 模式".into());
        }
        let path = path.ok_or("missing_stage")?;
        let file = if is_core && path.is_dir() {
            path.join("plughelm.exe")
        } else {
            path.clone()
        };
        if is_core {
            let test = job.join("probe.exe");
            fs::copy(&file, &test).map_err(|_| "probe_copy")?;
            let result = probe(&test, index["version"].as_str());
            let _ = fs::remove_file(test);
            result?;
        }
        let helper = job.join("finish.exe");
        fs::copy(std::env::current_exe().map_err(|_| "exe")?, &helper).map_err(|_| "helper")?;
        let mut child = Command::new(helper)
            .current_dir(&job)
            .arg("--finish")
            .arg(id)
            .arg(&file)
            .arg(info["pid"].to_string())
            .creation_flags(0x08000000)
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
            .map_err(|_| "handoff")?;
        if let Err(e) = host.get("exit", "") {
            let _ = child.kill();
            let _ = child.wait();
            return Err(e);
        }
        return Ok("等待退出后替换".into());
    }
    replace(host, id, path.as_deref(), &prev, &job.join("failed"))?;
    Ok("完成".into())
}
pub(super) fn backup(dir: &Path) -> Result<PathBuf> {
    fs::read_dir(dir)
        .map_err(|_| "no_backup")?
        .flatten()
        .map(|e| e.path().join("previous"))
        .filter(|p| p.exists())
        .max()
        .ok_or("no_backup".into())
}
fn probe(exe: &Path, expected: Option<&str>) -> Result<()> {
    let result = Command::new(exe)
        .creation_flags(0x08000000)
        .arg("--version")
        .output()
        .map_err(|_| "probe")?;
    let v: Value = serde_json::from_slice(&result.stdout).map_err(|_| "probe")?;
    if !result.status.success() || v["protocol"] != 2 || expected.is_some_and(|s| v["version"] != s) {
        return Err("incompatible_manager".into());
    }
    Ok(())
}
fn launch(host: &Host) -> Result<()> {
    let mut proc = Command::new(host.0.join("plughelm.exe"))
        .current_dir(&host.0)
        .arg("daemon")
        .creation_flags(0x08000000)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|_| "launch")?;
    for _ in 0..100 {
        sleep(Duration::from_millis(100));
        if proc.try_wait().map_err(|_| "wait")?.is_some() {
            return Err("startup_failed".into());
        }
        if Command::new(host.0.join("plugins/update/update.exe"))
            .creation_flags(0x08000000)
            .arg("--ready")
            .arg(proc.id().to_string())
            .status()
            .is_ok_and(|s| s.success())
        {
            return Ok(());
        }
    }
    let _ = proc.kill();
    let _ = proc.wait();
    Err("restart_timeout".into())
}
pub fn finish() -> Result<()> {
    let exe = std::env::current_exe()
        .and_then(|p| p.canonicalize())
        .map_err(|_| "path")?;
    let job = exe.parent().ok_or("path")?;
    let host = Host(job.ancestors().nth(5).ok_or("root")?.to_owned());
    let args: Vec<_> = std::env::args_os().collect();
    if args.len() != 5 || exe.file_name() != Some("finish.exe".as_ref()) {
        return Err("invalid_handoff".into());
    }
    let id = args[2].to_str().ok_or("target")?;
    if !matches!(id, "manager" | "update") {
        return Err("target".into());
    }
    let base = data(&host).join("packages").join(id);
    let next = Path::new(&args[3]).canonicalize().map_err(|_| "stage")?;
    if job.parent() != Some(&base) || !next.starts_with(&base) {
        return Err("invalid_stage".into());
    }
    let pid: u32 = args[4].to_string_lossy().parse().map_err(|_| "pid")?;
    unsafe {
        use windows_sys::Win32::{Foundation::*, System::Threading::*};
        let process = OpenProcess(PROCESS_SYNCHRONIZE, 0, pid);
        if !process.is_null() {
            let status = WaitForSingleObject(process, 30000);
            CloseHandle(process);
            if status != WAIT_OBJECT_0 {
                return Err("manager_busy".into());
            }
        }
    }
    let dest = if id == "manager" {
        host.0.join("plughelm.exe")
    } else {
        host.0.join("plugins/update")
    };
    let old = job.join("previous");
    let result = rename(&dest, &old)
        .and_then(|_| rename(&next, &dest))
        .and_then(|_| launch(&host));
    if let Err(e) = result {
        if old.exists() {
            if dest.exists() {
                rename(&dest, &job.join("failed"))?
            }
            rename(&old, &dest)?;
        }
        launch(&host)?;
        crate::log(&host, &format!("{id}: 已回滚 {e}"));
        return Err(e);
    }
    crate::log(&host, &format!("{id}: 已完成替换"));
    Ok(())
}
