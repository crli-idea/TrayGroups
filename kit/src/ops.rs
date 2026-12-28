use super::{json, Group, Host, Result, Value};
pub const LIFECYCLE: [&str; 6] = ["enable", "disable", "start", "stop", "restart", "reload"];
pub fn lookup<'a>(rows: &'a [Value], id: &str) -> Option<&'a Value> {
    rows.iter().find(|r| r["id"] == id)
}
pub fn title(rows: &[Value], id: &str) -> String {
    let Some(row) = lookup(rows, id) else {
        return format!("{id}  · 未安装");
    };
    let name = row["installed"]["name"].as_str().unwrap_or(id);
    let status = if !row["installed"].is_object() {
        "不可用"
    } else if row["enabled"] != true {
        "已禁用"
    } else if row["installed"]["mode"] == "once" {
        "按需"
    } else if row["state"] == "ready" {
        "运行中"
    } else if row["state"] == "stopped" {
        "已停止"
    } else {
        row["state"].as_str().unwrap_or("未知")
    };
    format!("{name}  · {status}")
}
pub fn lines(group: &Group, rows: &[Value], depth: usize) -> Vec<String> {
    let prefix = "  ".repeat(depth);
    let mut result = vec![];
    for g in &group.groups {
        let ids = g.members();
        let count = ids
            .iter()
            .filter(|id| lookup(rows, id).is_some_and(|v| v["state"] == "ready" && v["installed"]["mode"] != "once"))
            .count();
        result.push(format!("{prefix}{} ({})  {count}/{}", g.name, g.id, ids.len()));
        result.extend(lines(g, rows, depth + 1));
    }
    result.extend(
        group
            .plugins
            .iter()
            .map(|p| format!("{prefix}{} [{p}]", title(rows, p))),
    );
    result
}
impl Host {
    pub fn change(&self, op: &str, targets: &[String], rows: &[Value], preview: bool) -> Result<Value> {
        if !LIFECYCLE.contains(&op) {
            return Err("invalid_operation".into());
        }
        let mut output = vec![];
        for id in targets {
            let result = (|| {
                let r = lookup(rows, id).ok_or("missing_plugin")?;
                if r["installed"].is_null() && !matches!(op, "stop" | "disable") {
                    return Err("unavailable".into());
                }
                if matches!(op, "restart" | "start" | "reload") && r["enabled"] != true {
                    return Err("disabled".into());
                }
                let req = json!({"op":op,"plugin":id,"revision":r["revision"]});
                if preview {
                    Ok(req)
                } else {
                    self.request(req)
                }
            })();
            output.push(match result {
                Ok(v) => json!({"plugin":id,"result":v}),
                Err(e) => json!({"plugin":id,"error":e}),
            })
        }
        Ok(Value::Array(output))
    }
    pub fn automatic(&self, ids: &[String], on: bool, preview: bool) -> Result<Value> {
        let (mut cfg, rev) = self.config("update")?;
        for id in ids {
            if !super::groups::valid(id) {
                return Err("invalid_target".into());
            }
            let item = if id == "manager" {
                &mut cfg["manager"]
            } else {
                &mut cfg["plugins"][id]
            };
            if on
                && (!item["source"].as_str().is_some_and(|v| !v.is_empty())
                    || !["sha256", "public_key"]
                        .iter()
                        .any(|k| item[k].as_str().is_some_and(|v| !v.is_empty())))
            {
                return Err(format!("{id}: 请先设置更新来源和校验信息"));
            }
            item["auto_update"] = json!(on);
        }
        self.patch(
            "update",
            rev,
            json!({"manager":cfg["manager"],"plugins":cfg["plugins"]}),
            if preview { "preview" } else { "commit" },
        )
    }
    pub fn config(&self, id: &str) -> Result<(Value, u64)> {
        let cfg = self.get("config", id)?;
        let mut fields = cfg["defaults"].clone();
        if let Some(values) = cfg["node"]["settings"].as_object() {
            for (k, v) in values {
                fields[k] = v.clone()
            }
        }
        Ok((fields, cfg["node"]["revision"].as_u64().unwrap_or(0)))
    }
    pub fn patch(&self, id: &str, rev: u64, patch: Value, op: &str) -> Result<Value> {
        let result = self.request(json!({"op":op,"plugin":id,"revision":rev,"patch":patch}))?;
        if let Some(error) = result["error"].as_str() {
            return Err(format!("saved_but_not_applied: {error}"));
        }
        Ok(result)
    }
}

/// Both windows submit the same validated patch at the revision they displayed.
pub fn update_patch(cfg: &Value, id: &str, values: &[String]) -> Result<Value> {
    let [source, hash, public, pin, hours, automatic] = values else {
        return Err("缺少设置项".into());
    };
    let hours = hours
        .parse::<u64>()
        .ok()
        .filter(|v| (1..=720).contains(v))
        .ok_or("检查间隔应为 1–720 小时")?;
    if id.is_empty() {
        return Err("请选择组件".into());
    }
    if [hash, public]
        .iter()
        .any(|v| !v.is_empty() && (v.len() != 64 || !v.bytes().all(|b| b.is_ascii_hexdigit())))
    {
        return Err("公钥和 SHA256 需要 64 位十六进制字符".into());
    }
    let auto = automatic.parse::<bool>().map_err(|_| "自动更新设置无效")?;
    if auto && (source.is_empty() || (hash.is_empty() && public.is_empty())) {
        return Err("自动更新需设置来源，并填写公钥或 SHA256".into());
    }
    let key = if id == "manager" { "manager" } else { "plugins" };
    let mut draft = cfg[key].clone();
    let item = if id == "manager" { &mut draft } else { &mut draft[id] };
    item["source"] = json!(source);
    item["pin"] = json!(pin);
    item["sha256"] = json!(hash);
    item["public_key"] = json!(public);
    item["auto_update"] = json!(auto);
    Ok(json!({"check_hours":hours,(key):draft}))
}
