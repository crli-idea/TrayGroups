#![cfg_attr(not(test), windows_subsystem = "windows")]
#[path = "../../src/failure.rs"]
mod failure;
#[path = "../../src/mapping.rs"]
mod mapping;
mod repair;
use mapping::{active, Target};

fn main() {
    std::process::exit(worker())
}

fn worker() -> i32 {
    let Ok((target, repairing)) = serde_json::from_reader::<_, (Target, bool)>(std::io::stdin().lock()) else {
        return 87;
    };
    if !target.unchanged() || !active() {
        return 1237;
    }
    if repairing {
        repair::reconnect(&target) as i32
    } else {
        target.probe()
    }
}
