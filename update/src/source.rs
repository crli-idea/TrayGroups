//! An index is pinned by hash or signed with a configured Ed25519 public key.
//! Only declared files with matching digests can enter a staging directory.
use group_kit::{groups::valid, Result, Value};
use ring::{
    digest::{digest, SHA256},
    signature::{UnparsedPublicKey, ED25519},
};
use std::{fs, path::Path, process::Command};
pub fn version(s: &str) -> Result<[u32; 3]> {
    s.split('.')
        .map(str::parse)
        .collect::<std::result::Result<Vec<_>, _>>()
        .ok()
        .and_then(|v| v.try_into().ok())
        .ok_or_else(|| "invalid_version".into())
}
fn unhex(s: &str) -> Result<Vec<u8>> {
    if s.len() != 64 || !s.is_ascii() {
        return Err("key_or_hash_length".into());
    }
    (0..64)
        .step_by(2)
        .map(|n| u8::from_str_radix(&s[n..n + 2], 16).map_err(|_| "bad_hex".into()))
        .collect()
}
fn verify(data: &[u8], hash: &str) -> Result<()> {
    if digest(&SHA256, data).as_ref() != unhex(hash)? {
        return Err("hash_mismatch".into());
    }
    Ok(())
}
pub fn safe(name: &str) -> bool {
    !name.is_empty()
        && name.len() <= 240
        && name.split('/').all(|s| {
            let base = s.split('.').next().unwrap_or_default().to_uppercase();
            !s.is_empty()
                && !s.starts_with('.')
                && !s.ends_with('.')
                && !s.ends_with(' ')
                && !matches!(base.as_str(), "AUX" | "NUL" | "CON" | "PRN")
                && !(base.len() == 4
                    && (base.starts_with("COM") || base.starts_with("LPT"))
                    && base.as_bytes()[3].is_ascii_digit())
                && s.bytes().all(|b| b.is_ascii_alphanumeric() || b" _.-".contains(&b))
        })
}
fn download(source: &str, name: &str, limit: usize) -> Result<Vec<u8>> {
    if !safe(name) {
        return Err("unsafe_name".into());
    }
    if let Some(repo) = source.strip_prefix("github:") {
        if repo.split('/').count() != 2 || !safe(repo) || repo.contains(' ') {
            return Err("invalid_repo".into());
        }
        let url = format!("https://github.com/{repo}/releases/latest/download/{name}");
        let mut cmd =
            Command::new(Path::new(&std::env::var_os("SystemRoot").ok_or("system_root")?).join("System32/curl.exe"));
        use std::os::windows::process::CommandExt;
        let result = cmd
            .creation_flags(0x08000000)
            .args([
                "-q",
                "-fsSL",
                "--proto",
                "=https",
                "--proto-redir",
                "=https",
                "--max-time",
                "60",
                "--max-filesize",
                &limit.to_string(),
                &url,
            ])
            .output()
            .map_err(|_| "curl_unavailable")?;
        if !result.status.success() || result.stdout.len() > limit {
            return Err("download_failed".into());
        }
        return Ok(result.stdout);
    }
    let dir = Path::new(source);
    if !dir.is_absolute() {
        return Err("local_source_must_be_absolute".into());
    }
    let base = dir.canonicalize().map_err(|_| "source_unavailable")?;
    let file = base.join(name).canonicalize().map_err(|_| "missing_file")?;
    if !file.starts_with(base) || !file.is_file() || file.metadata().map_err(|_| "metadata")?.len() > limit as u64 {
        return Err("invalid_file".into());
    }
    fs::read(file).map_err(|e| e.to_string())
}
pub fn policy<'a>(cfg: &'a Value, id: &str) -> &'a Value {
    if id == "manager" {
        &cfg["manager"]
    } else {
        &cfg["plugins"][id]
    }
}
pub fn validate(cfg: &Value) -> bool {
    if !cfg["check_hours"].as_u64().is_some_and(|n| (1..=720).contains(&n))
        || !cfg["plugins"].is_object()
        || !cfg["manager"].is_object()
    {
        return false;
    }
    cfg["plugins"]
        .as_object()
        .unwrap()
        .iter()
        .all(|(id, p)| valid(id) && id != "manager" && valid_policy(p))
        && valid_policy(&cfg["manager"])
}
fn valid_policy(policy: &Value) -> bool {
    let s = |key: &str| policy[key].as_str().unwrap_or("");
    policy.is_object()
        && ["public_key", "sha256"]
            .iter()
            .all(|k| s(k).is_empty() || unhex(s(k)).is_ok())
        && (s("pin").is_empty() || version(s("pin")).is_ok())
        && (policy["auto_update"] != true
            || (!s("source").is_empty() && (!s("public_key").is_empty() || !s("sha256").is_empty())))
}
pub fn index(policy: &Value, id: &str) -> Result<Value> {
    let src = policy["source"]
        .as_str()
        .filter(|x| !x.is_empty())
        .ok_or("未设置来源")?;
    let key = policy["public_key"].as_str().unwrap_or("");
    let pin = policy["sha256"].as_str().unwrap_or("");
    if pin.is_empty() && key.is_empty() {
        return Err("untrusted_source".into());
    }
    let bytes = download(src, &format!("{id}.json"), 262144)?;
    if !pin.is_empty() {
        verify(&bytes, pin)?
    }
    if !key.is_empty() {
        let sig = download(src, &format!("{id}.sig"), 64)?;
        UnparsedPublicKey::new(&ED25519, unhex(key)?)
            .verify(&bytes, &sig)
            .map_err(|_| "invalid_signature")?;
    }
    let index: Value = serde_json::from_slice(&bytes).map_err(|_| "bad_catalog")?;
    if index["id"] != id || index["platform"] != "windows-x64" || index["protocol"] != 2 {
        return Err("wrong_package".into());
    }
    let v = index["version"].as_str().ok_or("missing_version")?;
    version(v)?;
    if policy["pin"].as_str().is_some_and(|pin| !pin.is_empty() && pin != v) {
        return Err("version_pinned".into());
    }
    Ok(index)
}
pub fn prepare(policy: &Value, index: &Value, stage: &Path) -> Result<()> {
    let files = index["files"]
        .as_array()
        .filter(|a| !a.is_empty() && a.len() <= 512)
        .ok_or("file_list")?;
    let mut total = 256 * 1024 * 1024;
    fs::create_dir(stage).map_err(|e| e.to_string())?;
    for file in files {
        let path = file["path"].as_str().filter(|p| safe(p)).ok_or("invalid_path")?;
        let data = download(
            policy["source"].as_str().ok_or("no_source")?,
            file["asset"].as_str().unwrap_or(path),
            total,
        )?;
        verify(&data, file["sha256"].as_str().ok_or("missing_hash")?)?;
        total -= data.len();
        let dest = stage.join(path);
        fs::create_dir_all(dest.parent().unwrap()).map_err(|e| e.to_string())?;
        use std::io::Write;
        fs::File::create_new(dest)
            .and_then(|mut f| f.write_all(&data))
            .map_err(|e| e.to_string())?;
    }
    if index["id"] == "manager" {
        if files.len() != 1 || !stage.join("plughelm.exe").is_file() {
            return Err("manager_entry".into());
        }
    } else {
        let m = manifest(stage)?;
        if m["id"] != index["id"]
            || m["version"] != index["version"]
            || m["protocol"] != 2
            || !m["platforms"]
                .as_array()
                .is_some_and(|a| a.iter().any(|v| v == "windows"))
            || !m["entry"].as_str().is_some_and(|s| safe(s) && stage.join(s).is_file())
        {
            return Err("invalid_manifest".into());
        }
    }
    Ok(())
}
pub fn manifest(path: &Path) -> Result<Value> {
    serde_yaml_ng::from_slice(&fs::read(path.join("plugin.yml")).map_err(|_| "missing_manifest")?)
        .map_err(|_| "manifest".into())
}
