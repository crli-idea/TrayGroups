use crate::mapping::Target;
use sha2::{Digest, Sha256};
use std::{
    fs::File,
    io::{self, Write},
    os::windows::{fs::OpenOptionsExt, process::CommandExt},
    path::Path,
    process::{Child, Command, Stdio},
    time::{Duration, Instant},
};
use windows_sys::Win32::{Storage::FileSystem::FILE_SHARE_READ, System::Threading::CREATE_NO_WINDOW};

pub struct Job {
    child: Child,
    deadline: Instant,
    pub repair: bool,
}
impl Job {
    pub fn start(home: &Path, target: &Target, repair: bool) -> io::Result<Self> {
        let exe = home.join("app").join("sshfs-io.exe");
        let mut file = File::options().read(true).share_mode(FILE_SHARE_READ).open(&exe)?;
        let mut hash = Sha256::new();
        io::copy(&mut file, &mut hash)?;
        if format!("{:x}", hash.finalize()) != env!("IO_HASH") {
            return Err(io::ErrorKind::InvalidData.into());
        }
        let child = Command::new(exe)
            .creation_flags(CREATE_NO_WINDOW)
            .stdin(Stdio::piped())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()?;
        let mut job = Self {
            child,
            repair,
            deadline: Instant::now() + Duration::from_secs(if repair { 28 } else { 3 }),
        };
        let data = serde_json::to_vec(&(target, repair))?;
        job.child
            .stdin
            .take()
            .ok_or(io::ErrorKind::BrokenPipe)?
            .write_all(&data)?;
        Ok(job)
    }
    pub fn poll(&mut self, now: Instant) -> Option<i32> {
        match self.child.try_wait() {
            Ok(Some(status)) => Some(status.code().unwrap_or(-1)),
            Ok(None) if now < self.deadline => None,
            Ok(None) => Some(1460),
            Err(_) => Some(-1),
        }
    }
}
impl Drop for Job {
    fn drop(&mut self) {
        if !matches!(self.child.try_wait(), Ok(Some(_))) {
            let _ = self.child.kill();
            let _ = self.child.wait();
        }
    }
}
