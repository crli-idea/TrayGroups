//! Shared ph grammar. Requests always use the calling executable’s own permissions.
use super::{json, ops, Host, Result, Value};
pub const HELP: &str = "ph list | tree | status ID | refresh | exit --yes | shell
ph enable|disable|start|stop|restart|reload ID
ph group OP PATH | group create|rename PATH NAME | group delete PATH
ph group assign ID PATH [POSITION] | group move PATH PARENT [POSITION]   (- = root)
ph config get ID | config set|stage ID KEY VALUE | call ID COMMAND [JSON]
ph check|install|update|uninstall|rollback ID|--all | group update PATH
ph auto ID on|off | group auto PATH on|off
options: --dry-run --json --yes (confirm group/package changes)";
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
        ["list"] if !raw => {
            let rows = host.list()?;
            let lines = rows
                .iter()
                .filter_map(|r| r["id"].as_str())
                .map(|id| format!("{id:16} {}", ops::title(&rows, id)))
                .collect::<Vec<_>>();
            Ok(json!(lines.join("\n")))
        }
        ["refresh"] if preview => Ok(json!({"op":"refresh"})),
        ["list" | "refresh"] => host.get(args[0], ""),
        ["exit"] if preview => Ok(json!({"op":"exit"})),
        ["exit"] if !yes => Err("use --yes: exit".into()),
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
pub fn run(host: &Host, args: &[String]) -> Result<Value> {
    let flag = |s: &str| args.iter().any(|a| a == s);
    let clean: Vec<_> = args
        .iter()
        .map(String::as_str)
        .filter(|a| !matches!(*a, "--json" | "--dry-run" | "--yes"))
        .collect();
    let raw = flag("--json");
    dispatch(host, &clean, flag("--dry-run"), flag("--yes"), raw)
}
// Quotes group an argument. Backslashes are literal so Windows paths survive unchanged.
pub fn words(line: &str) -> std::result::Result<Vec<String>, &'static str> {
    let mut args = Vec::new();
    let mut chars = line.chars().peekable();
    while let Some(c) = chars.next() {
        if c.is_whitespace() {
            continue;
        }
        let mut word = String::new();
        if matches!(c, '"' | '\'') {
            loop {
                match chars.next() {
                    None => return Err("引号未闭合"),
                    Some(q) if q == c => {
                        if chars.next_if_eq(&q).is_none() {
                            break;
                        }
                        word.push(q);
                    }
                    Some(q) => word.push(q),
                }
            }
            if chars.peek().is_some_and(|q| !q.is_whitespace()) {
                return Err("参数之间请留空格");
            }
        } else {
            word.push(c);
            while let Some(q) = chars.next_if(|q| !q.is_whitespace()) {
                word.push(q);
            }
        }
        args.push(word);
    }
    Ok(args)
}

#[test]
fn shell_arguments() {
    assert_eq!(
        words(r#"set '日 常' "C:\Small Soft\X" '' '{"n": 1}'"#).unwrap(),
        ["set", "日 常", r"C:\Small Soft\X", "", r#"{"n": 1}"#]
    );
    assert!(words("set 'oops").is_err());
}
