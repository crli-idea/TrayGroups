#[cfg(windows)]
mod layout;
#[cfg(windows)]
use sha2::{Digest, Sha256};
#[cfg(windows)]
use std::{env, fs, path::PathBuf};

#[cfg(windows)]
fn main() {
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-changed=layout.rs");
    layout::compile().expect("invalid layout");
    // Bind the short-lived I/O helper to the approved DLL, even if the package is replaced.
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    let io = out
        .ancestors()
        .find(|dir| dir.ends_with("build"))
        .unwrap()
        .parent()
        .unwrap()
        .join("sshfs-io.exe");
    println!("cargo:rerun-if-changed={}", io.display());
    let bytes = fs::read(io).expect("build worker/Cargo.toml with the same profile and target directory first");
    println!("cargo:rustc-env=IO_HASH={:x}", Sha256::digest(bytes));
}

#[cfg(not(windows))]
fn main() {}
