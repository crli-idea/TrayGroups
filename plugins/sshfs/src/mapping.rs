use serde::{Deserialize, Serialize};
use std::{mem::size_of, ptr::null_mut};
use windows_sys::Win32::{
    Foundation::*,
    NetworkManagement::WNet::*,
    Storage::FileSystem::QueryDosDeviceW,
    System::{Registry::*, RemoteDesktop::*},
};

pub fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain([0]).collect()
}
pub fn string(buf: &[u16]) -> String {
    String::from_utf16_lossy(&buf[..buf.iter().position(|c| *c == 0).unwrap_or(buf.len())])
}

pub fn active() -> bool {
    unsafe {
        let mut data = null_mut();
        let mut size = 0;
        if WTSQuerySessionInformationW(
            WTS_CURRENT_SERVER_HANDLE,
            WTS_CURRENT_SESSION,
            WTSSessionInfoEx,
            &mut data,
            &mut size,
        ) == 0
        {
            return false;
        }
        let mut valid = false;
        if !data.is_null() && size as usize >= size_of::<WTSINFOEXW>() {
            let info = &*data.cast::<WTSINFOEXW>();
            let status = &info.Data.WTSInfoExLevel1;
            valid = info.Level == 1
                && status.SessionState == WTSActive
                && status.SessionFlags == WTS_SESSIONSTATE_UNLOCK as i32;
        }
        WTSFreeMemory(data.cast());
        valid
    }
}

pub fn endpoint(remote: &str) -> Option<(&str, u16)> {
    let (provider, login) = remote.strip_prefix(r"\\")?.split_once('\\')?;
    if !matches!(
        provider.to_ascii_lowercase().as_str(),
        "sshfs.k" | "sshfs.kr"
    ) || remote.len() > 240
    {
        return None;
    }
    let (login, port) = match login.split_once('!') {
        None => (login, 22),
        Some((login, num)) if num.bytes().all(|b| b.is_ascii_digit()) => (login, num.parse().ok()?),
        _ => return None,
    };
    let (user, host) = login.split_once('@')?;
    for name in [user, host] {
        if name.is_empty()
            || name.starts_with('-')
            || !name
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b"._-".contains(&b))
        {
            return None;
        }
    }
    (port != 0).then_some((login, port))
}

pub fn device(drive: &str) -> Option<String> {
    let mut buf = [0u16; 2048];
    unsafe {
        if QueryDosDeviceW(wide(drive).as_ptr(), buf.as_mut_ptr(), buf.len() as u32) > 0 {
            return Some(string(&buf));
        }
        (GetLastError() == ERROR_FILE_NOT_FOUND).then(String::new)
    }
}

#[derive(Clone, PartialEq, Debug, Serialize, Deserialize)]
pub struct Target {
    pub drive: String,
    pub remote: String,
    pub volume: String,
}

impl Target {
    pub fn saved(letter: char) -> Option<Self> {
        if !letter.is_ascii_uppercase() {
            return None;
        }
        let key = wide(&format!(r"Network\{letter}"));
        let mut buf = [0u16; 512];
        let mut n = size_of_val(&buf) as u32;
        let code = unsafe {
            RegGetValueW(
                HKEY_CURRENT_USER,
                key.as_ptr(),
                wide("RemotePath").as_ptr(),
                RRF_RT_REG_SZ,
                null_mut(),
                buf.as_mut_ptr().cast(),
                &mut n,
            )
        };
        if code != 0 {
            return None;
        }
        let remote = string(&buf);
        endpoint(&remote)?;
        let drive = format!("{letter}:");
        let volume = device(&drive)?;
        Some(Self {
            drive,
            remote,
            volume,
        })
    }
    pub fn matches(&self) -> bool {
        self.volume
            .strip_prefix(r"\Device\Volume{")
            .and_then(|p| p.split_once('}'))
            .is_some_and(|(_, suffix)| suffix == &self.remote[1..])
    }
    pub fn unchanged(&self) -> bool {
        self.drive.chars().next().and_then(Self::saved).as_ref() == Some(self)
    }
    pub fn connected(&self) -> bool {
        let mut buf = [0u16; 512];
        let mut n = buf.len() as u32;
        let code =
            unsafe { WNetGetConnectionW(wide(&self.drive).as_ptr(), buf.as_mut_ptr(), &mut n) };
        code == 0 && string(&buf) == self.remote
    }
    pub fn probe(&self) -> i32 {
        if !self.matches() || !self.unchanged() {
            return ERROR_RETRY as i32;
        }
        match std::fs::read_dir(format!("{}\\", self.drive))
            .and_then(|mut dir| dir.next().transpose())
        {
            Ok(_) => 0,
            Err(e) => e.raw_os_error().unwrap_or(-1),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn key_mappings_only() {
        assert_eq!(
            endpoint(r"\\sshfs.kr\person@lab!2200"),
            Some(("person@lab", 2200))
        );
        for s in [
            r"\\sshfs\person@lab",
            r"\\host@SSL\DavWWWRoot",
            r"\\server\data",
            r"\\sshfs.k\p@lab!0",
            r"\\sshfs.k\-f@lab",
            r"\\sshfs.k\p@lab\folder",
        ] {
            assert!(endpoint(s).is_none())
        }
        let mut t = Target {
            drive: "R:".into(),
            remote: r"\\sshfs.k\p@host".into(),
            volume: r"\Device\Volume{1}\sshfs.k\p@host".into(),
        };
        assert!(t.matches());
        t.volume = r"\Device\HarddiskVolume3".into();
        assert!(!t.matches());
        t.volume = r"\Device\Volume{2}\sshfs.k\p@other".into();
        assert!(!t.matches());
    }
}
