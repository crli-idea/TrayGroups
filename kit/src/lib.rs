//! Shared client code for the collection. Never writes the manager's YAML.
pub mod command;
pub mod groups;
pub mod ops;
#[cfg(all(feature = "native", windows))]
pub mod page;
#[cfg(all(feature = "native", windows))]
pub mod style;
pub use groups::Group;
pub use plughelm_ui as ui;
pub use serde_json::{json, Value};
use std::{
    env,
    io::{BufRead, BufReader, Read, Write},
    path::{Path, PathBuf},
};
pub type Result<T> = std::result::Result<T, String>;

#[derive(Clone)]
pub struct Host(pub PathBuf);
impl Host {
    pub fn locate() -> Result<Self> {
        let exe = env::current_exe().map_err(|e| e.to_string())?;
        let path = exe.ancestors().nth(3).ok_or("invalid package layout")?;
        Ok(Self(path.to_owned()))
    }
    pub fn request(&self, mut req: Value) -> Result<Value> {
        req["id"] = json!(1);
        let mut data = req.to_string();
        data.push('\n');
        if data.len() > 65536 {
            return Err("request_too_large".into());
        }
        let mut io = connect(&self.0).map_err(|e| format!("manager_offline: {e}"))?;
        io.write_all(data.as_bytes()).map_err(|e| e.to_string())?;
        let mut line = String::new();
        BufReader::new(io)
            .take(4194304)
            .read_line(&mut line)
            .map_err(|_| "unknown_result")?;
        let mut response: Value = serde_json::from_str(&line).map_err(|_| "unknown_result")?;
        if response["id"] != 1 {
            return Err("wrong_response".into());
        }
        if let Some(error) = response["error"].as_str() {
            return Err(error.into());
        }
        Ok(response["result"].take())
    }
    pub fn get(&self, op: &str, id: &str) -> Result<Value> {
        self.request(json!({"op":op,"plugin":id}))
    }
    pub fn call(&self, id: &str, command: &str, params: Value) -> Result<Value> {
        self.request(json!({"op":"call","plugin":id,"command":command,"params":params}))
    }
    pub fn list(&self) -> Result<Vec<Value>> {
        serde_json::from_value(self.get("list", "")?).map_err(|_| "invalid_list".into())
    }
    pub fn view(&self, id: &str) -> Result<ui::View> {
        if !groups::valid(id) {
            return Err("invalid_id".into());
        }
        let personal = self.0.join("data/tray/menus").join(id);
        let mut result = view(&self.0.join("plugins").join(id))?;
        if personal.join("ui.yml").is_file() {
            result.menu = view(&personal)?.menu;
        }
        Ok(result)
    }
    pub fn groups(&self) -> Result<(Group, u64)> {
        let cfg = self.get("config", "control")?;
        let mut root = Group::default();
        let custom = &cfg["node"]["settings"]["groups"];
        root.groups = if custom.is_array() {
            serde_json::from_value(custom.clone()).map_err(|e| e.to_string())?
        } else {
            groups::defaults(&self.0.join("collections"))?
        };
        root.check()?;
        Ok((root, cfg["node"]["revision"].as_u64().unwrap_or(0)))
    }
}
pub fn view(path: &Path) -> Result<ui::View> {
    match std::fs::read_to_string(path.join("ui.yml")) {
        Ok(t) => ui::View::parse(&t),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(ui::View::default()),
        Err(e) => Err(e.to_string()),
    }
}
fn hash(path: &[u8]) -> u64 {
    path.iter().fold(0xcbf29ce484222325, |h, b| {
        (h ^ u64::from(*b)).wrapping_mul(0x100000001b3)
    })
}
#[cfg(windows)]
fn connect(root: &Path) -> std::io::Result<std::fs::File> {
    use std::os::windows::fs::OpenOptionsExt;
    let key = hash(root.canonicalize()?.to_string_lossy().to_lowercase().as_bytes());
    let name = format!(r"\\.\pipe\plughelm-{key:016x}");
    for i in 0..20 {
        match std::fs::OpenOptions::new()
            .read(true)
            .write(true)
            .security_qos_flags(0x10000)
            .open(&name)
        {
            Err(e) if e.raw_os_error() == Some(231) && i < 19 => {
                std::thread::sleep(std::time::Duration::from_millis(10))
            }
            result => return result,
        }
    }
    unreachable!()
}
#[cfg(unix)]
fn connect(root: &Path) -> std::io::Result<std::os::unix::net::UnixStream> {
    use std::os::{
        linux::net::SocketAddrExt,
        unix::{
            fs::MetadataExt,
            net::{SocketAddr, UnixStream},
        },
    };
    let uid = std::fs::metadata("/proc/self")?.uid();
    let key = hash(root.canonicalize()?.as_os_str().as_encoded_bytes());
    let io = UnixStream::connect_addr(&SocketAddr::from_abstract_name(format!("plughelm-{uid}-{key:016x}"))?)?;
    io.set_read_timeout(Some(std::time::Duration::from_secs(20)))?;
    Ok(io)
}
