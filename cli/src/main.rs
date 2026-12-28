use group_kit::{json, ops, Host, Result, Value};
use std::{env, process::ExitCode};
const HELP: &str = "ph list | tree | status ID | refresh | exit
ph enable|disable|start|stop|restart|reload ID
ph group OP PATH | group create|rename PATH NAME | group delete PATH
ph group assign ID PATH [POSITION] | group move PATH PARENT [POSITION]   (- = root)
ph config get ID | config set|stage ID KEY VALUE | call ID COMMAND [JSON]
ph check|install|update|uninstall|rollback ID|--all | group update PATH
ph auto ID on|off | group auto PATH on|off
options: --dry-run --json --yes (confirm group/package changes)";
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
                        .arg("shell")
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
fn edit(host: &Host, args: &[&str], preview: bool) -> Result<Value> {
    let (mut tree, rev) = host.groups()?;
    let (&op, rest) = args.split_first().ok_or("group operation")?;
    let (&path, rest) = rest.split_first().ok_or("group path")?;
    let (arg, pos) = match rest {
        [] if op == "delete" => ("", usize::MAX),
        [s] if op != "delete" => (*s, usize::MAX),
        [s, n] if matches!(op, "move" | "assign") => (*s, n.parse().map_err(|_| "invalid_position")?),
        _ => return Err("invalid_group_arguments".into()),
    };
    tree.edit(op, path, if arg == "-" { "" } else { arg }, pos)?;
    if preview {
        Ok(json!(tree.groups))
    } else {
        tree.save(host, rev)
    }
}

fn dispatch(host: &Host, args: &[&str], preview: bool, yes: bool, raw: bool) -> Result<Value> {
    match args {
        [] | ["help" | "--help" | "-h"] => Ok(json!(HELP)),
        ["list" | "refresh"] => host.get(args[0], ""),
        ["exit"] if yes && !preview => host.get("exit", ""),
        ["status", id] => host.get("status", id),
        ["tree"] => {
            let rows = host.list()?;
            let (mut tree, _) = host.groups()?;
            tree.populate(&rows);
            Ok(if raw {
                json!({"tree":tree,"plugins":rows})
            } else {
                json!(ops::lines(&tree, &rows, 0).join("\n"))
            })
        }
        ["config", "get", id] => host.get("config", id),
        ["config", mode @ ("set" | "stage"), id, key, value] => {
            if *id == "control" && *key == "groups" {
                return Err("use ph group".into());
            }
            let (cfg, rev) = host.config(id)?;
            let view = host.view(id)?;
            let v = if let Some(field) = view.settings.fields.iter().find(|f| f.key == *key) {
                field.parse(value)?
            } else if cfg[key].is_string() {
                json!(value)
            } else {
                serde_json::from_str(value).unwrap_or(json!(value))
            };
            let op = if preview {
                "preview"
            } else if *mode == "stage" {
                "stage"
            } else {
                "commit"
            };
            host.patch(id, rev, json!({(*key):v}), op)
        }
        ["call", id, cmd, params @ ..] if params.len() <= 1 && !preview => {
            let params = serde_json::from_str(params.first().copied().unwrap_or("{}")).map_err(|_| "invalid_json")?;
            host.call(id, cmd, params)
        }
        ["auto", id, value] | ["group", "auto", id, value] => {
            let targets = if args.len() == 4 {
                host.groups()?.0.find(id)?.members()
            } else {
                vec![id.to_string()]
            };
            if !preview && !yes {
                return Err(format!("use --yes: {}", targets.join(", ")));
            }
            host.automatic(
                &targets,
                match *value {
                    "on" => true,
                    "off" => false,
                    _ => return Err("use on or off".into()),
                },
                preview,
            )
        }
        ["group", op, ..] if matches!(*op, "assign" | "move" | "rename" | "create" | "delete") => {
            edit(host, &args[1..], preview)
        }
        ["group", op, path] | [op, path] => {
            let group = args.len() == 3;
            let mut ids: Vec<String> = if group {
                if path.is_empty() || *path == "/" {
                    return Err("missing_group".into());
                }
                host.groups()?.0.find(path)?.members()
            } else if *path == "--all" {
                host.list()?
                    .iter()
                    .filter_map(|r| r["id"].as_str().map(str::to_owned))
                    .collect()
            } else {
                vec![path.to_string()]
            };
            let package = matches!(*op, "update" | "install" | "uninstall" | "rollback" | "check");
            if !package && !ops::LIFECYCLE.contains(op) {
                return Err(HELP.into());
            }
            if (package || group || *path == "--all") && *op != "check" && !yes && !preview {
                return Err(format!("use --yes: {op} {}", ids.join(", ")));
            }
            ids.sort_by_key(|v| v == "cli");
            if !package {
                return host.change(op, &ids, &host.list()?, preview);
            }
            let command = match *op {
                "update" => "update.apply",
                "uninstall" => "update.remove",
                "install" => "update.install",
                "check" => "update.check",
                _ => "update.rollback",
            };
            if preview {
                return Ok(json!({"command":command,"plugins":ids}));
            }
            host.call("update", command, json!({"plugins":ids,"confirmed":yes}))
        }
        _ => Err(HELP.into()),
    }
}
fn execute(args: &[String]) -> bool {
    let flag = |s: &str| args.iter().any(|a| a == s);
    let clean: Vec<_> = args
        .iter()
        .map(String::as_str)
        .filter(|a| !matches!(*a, "--json" | "--dry-run" | "--yes"))
        .collect();
    let raw = flag("--json");
    match Host::locate().and_then(|h| dispatch(&h, &clean, flag("--dry-run"), flag("--yes"), raw)) {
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
    if args == ["shell"] {
        #[cfg(windows)]
        unsafe {
            use std::os::windows::io::IntoRawHandle;
            use windows_sys::Win32::System::Console::*;
            for (kind, name) in [
                (STD_INPUT_HANDLE, "CONIN$"),
                (STD_OUTPUT_HANDLE, "CONOUT$"),
                (STD_ERROR_HANDLE, "CONOUT$"),
            ] {
                if let Ok(handle) = std::fs::OpenOptions::new().read(true).write(true).open(name) {
                    SetStdHandle(kind, handle.into_raw_handle());
                }
            }
        }
        println!("{HELP}");
        for line in std::io::stdin().lines().map_while(std::result::Result::ok) {
            if line.trim() == "quit" {
                break;
            }
            execute(&line.split_whitespace().map(String::from).collect::<Vec<_>>());
        }
        return ExitCode::SUCCESS;
    }
    if execute(&args) {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    }
}
