mod resources {
    include!("../kit/native/resources.rs");
    pub fn compile() {
        main()
    }
}
use sha2::{Digest, Sha256};
use std::{env, fs, path::PathBuf};
fn main() {
    resources::compile();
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
