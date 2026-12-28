mod shell;
use group_kit::{
    command::{self, HELP},
    json, Host, Value,
};
use std::{env, process::ExitCode};
struct Cli;
impl peer::Service for Cli {
    type Settings = Value;
    fn validate(_: &Value) -> peer::Result<()> {
        Ok(())
    }
    fn start(_: Value) -> peer::Result<Self> {
        Ok(Self)
    }
    fn call(&mut self, method: &str, _: &Value) -> peer::Result<Value> {
        match method {
            "cli.help" => Ok(json!(HELP)),
            "cli.open" => {
                #[cfg(windows)]
                {
                    use std::os::windows::process::CommandExt;
                    std::process::Command::new(env::current_exe().map_err(|_| "entry")?)
                        .arg("--console")
                        .creation_flags(0x10)
                        .spawn()
                        .map_err(|_| "open")?;
                    Ok(json!({"opened":true}))
                }
                #[cfg(not(windows))]
                {
                    Ok(json!(HELP))
                }
            }
            _ => Err("unsupported"),
        }
    }
}
fn execute(args: &[String]) -> bool {
    let raw = args.iter().any(|v| v == "--json");
    match Host::locate().and_then(|h| command::run(&h, args)) {
        Ok(v) => {
            if !raw && v.is_string() {
                println!("{}", v.as_str().unwrap())
            } else if raw {
                println!("{v}")
            } else {
                println!("{v:#}")
            }
            !v.as_array()
                .is_some_and(|a| a.iter().any(|r| !r["error"].is_null() && r.get("plugin").is_some()))
        }
        Err(e) => {
            if raw {
                println!("{}", json!({"error":e}))
            } else {
                eprintln!("{e}")
            }
            false
        }
    }
}
fn main() -> ExitCode {
    let args: Vec<_> = env::args().skip(1).collect();
    if args.first().is_some_and(|s| s == "--managed") {
        #[cfg(windows)]
        unsafe {
            use windows_sys::Win32::{Foundation::*, System::Console::*};
            for id in [STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE] {
                SetHandleInformation(GetStdHandle(id), HANDLE_FLAG_INHERIT, 0);
            }
        }
        return peer::run::<Cli>("cli", env!("CARGO_PKG_VERSION"));
    }
    #[cfg(windows)]
    if args == ["--console"] && shell::console().is_err() {
        return ExitCode::FAILURE;
    }
    if args == ["shell"] || args == ["--console"] {
        return if shell::run().is_ok() {
            ExitCode::SUCCESS
        } else {
            ExitCode::FAILURE
        };
    }
    if execute(&args) {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    }
}
