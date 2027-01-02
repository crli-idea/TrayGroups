use crate::mapping::{active, endpoint, string, wide, Target};
#[cfg(windows)]
use std::os::windows::process::CommandExt;
use std::{
    mem::size_of,
    path::PathBuf,
    process::{Command, Stdio},
    ptr::null,
    thread::sleep,
    time::{Duration, Instant},
};
use windows_sys::Win32::{
    Foundation::*,
    NetworkManagement::WNet::*,
    System::{
        Diagnostics::ToolHelp::*, RemoteDesktop::ProcessIdToSessionId, SystemInformation::GetSystemDirectoryW,
        Threading::*,
    },
};

const STEP: Duration = Duration::from_millis(200);
type Traffic = Vec<(u32, u64, u64)>;

// Treat any active transfer in this logon session as a reason to defer a remount.
fn traffic() -> Option<Traffic> {
    let mut sample = vec![];
    unsafe {
        let mut own = 0;
        if ProcessIdToSessionId(GetCurrentProcessId(), &mut own) == 0 {
            return None;
        }
        let snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if snapshot == INVALID_HANDLE_VALUE {
            return None;
        }
        let mut item = PROCESSENTRY32W {
            dwSize: size_of::<PROCESSENTRY32W>() as u32,
            ..Default::default()
        };
        let mut more = Process32FirstW(snapshot, &mut item);
        while more != 0 {
            let pid = item.th32ProcessID;
            let mut session = 0;
            if matches!(
                string(&item.szExeFile).to_lowercase().as_str(),
                "sshfs.exe" | "ssh.exe" | "sshfs-win.exe"
            ) && ProcessIdToSessionId(pid, &mut session) != 0
                && session == own
            {
                let process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid);
                let mut io = IO_COUNTERS::default();
                let ok = !process.is_null() && GetProcessIoCounters(process, &mut io) != 0;
                if !process.is_null() {
                    CloseHandle(process);
                }
                if !ok {
                    CloseHandle(snapshot);
                    return None;
                }
                sample.push((pid, io.ReadTransferCount, io.WriteTransferCount));
            }
            more = Process32NextW(snapshot, &mut item);
        }
        CloseHandle(snapshot);
    }
    sample.sort();
    (!sample.is_empty()).then_some(sample)
}

fn idle() -> bool {
    let Some(before) = traffic() else {
        return false;
    };
    sleep(Duration::from_secs(2));
    traffic().as_ref() == Some(&before)
}

// Check the saved endpoint before disconnecting anything. Use only the user's
// existing OpenSSH configuration; no prompts and no changes to known hosts.
fn reachable(target: &Target) -> bool {
    let Some((login, port)) = endpoint(&target.remote) else {
        return false;
    };
    let mut path = [0u16; 512];
    let len = unsafe { GetSystemDirectoryW(path.as_mut_ptr(), path.len() as u32) };
    if len == 0 || len >= path.len() as u32 {
        return false;
    }
    let exe = PathBuf::from(string(&path)).join("OpenSSH/sftp.exe");
    let mut command = Command::new(exe);
    #[cfg(windows)]
    command.creation_flags(CREATE_NO_WINDOW);
    let Ok(mut child) = command
        .args([
            "-q",
            "-b",
            "NUL",
            "-oBatchMode=yes",
            "-oStrictHostKeyChecking=yes",
            "-oPreferredAuthentications=publickey",
            "-oConnectTimeout=4",
            "-P",
            &port.to_string(),
            login,
        ])
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
    else {
        return false;
    };
    let start = Instant::now();
    while start.elapsed() < Duration::from_secs(7) {
        if let Ok(Some(status)) = child.try_wait() {
            return status.success();
        }
        sleep(STEP);
    }
    let _ = child.kill();
    let _ = child.wait();
    false
}

impl Target {
    pub fn connected(&self) -> bool {
        let mut buf = [0u16; 512];
        let mut n = buf.len() as u32;
        let code = unsafe { WNetGetConnectionW(wide(&self.drive).as_ptr(), buf.as_mut_ptr(), &mut n) };
        code == 0 && string(&buf) == self.remote
    }
    pub fn probe(&self) -> i32 {
        if !self.matches() || !self.unchanged() {
            return ERROR_RETRY as i32;
        }
        match std::fs::read_dir(format!("{}\\", self.drive)).and_then(|mut dir| dir.next().transpose()) {
            Ok(_) => 0,
            Err(e) => e.raw_os_error().unwrap_or(-1),
        }
    }
}

pub fn reconnect(target: &Target) -> u32 {
    if !active() || !target.unchanged() {
        return ERROR_RETRY;
    }
    if !reachable(target) {
        return ERROR_NETWORK_UNREACHABLE;
    }
    if !target.volume.is_empty() {
        // Never disconnect a recovered drive, including after a timeout or a manual retry.
        let error = target.probe();
        if error == 0 {
            return 0;
        }
        if !crate::failure::transport_failure(error)
            || !target.matches()
            || !target.connected()
            || !idle()
            || !target.unchanged()
            || !active()
        {
            return ERROR_BUSY;
        }
        // Never force a disconnect, never delete the remembered connection.
        let code = unsafe { WNetCancelConnection2W(wide(&target.drive).as_ptr(), 0, 0) };
        if code != 0 {
            return code;
        }
    }
    let Some(letter) = target.drive.chars().next() else {
        return ERROR_INVALID_DRIVE;
    };
    for _ in 0..50 {
        let Some(now) = Target::saved(letter) else {
            return ERROR_RETRY;
        };
        if now.remote != target.remote || !active() {
            return ERROR_RETRY;
        }
        if now.volume.is_empty() {
            let mut local = wide(&now.drive);
            let mut remote = wide(&now.remote);
            let nr = NETRESOURCEW {
                dwType: RESOURCETYPE_DISK,
                lpLocalName: local.as_mut_ptr(),
                lpRemoteName: remote.as_mut_ptr(),
                ..Default::default()
            };
            if !now.unchanged() {
                return ERROR_RETRY;
            }
            return unsafe { WNetAddConnection2W(&nr, null(), null(), 0) };
        }
        if now.volume != target.volume {
            return if now.matches() { 0 } else { ERROR_ALREADY_ASSIGNED };
        }
        sleep(STEP);
    }
    ERROR_DEVICE_IN_USE
}
