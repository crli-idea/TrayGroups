use super::*;
#[test]
fn safe_edit() {
    let dir = std::env::temp_dir().join(format!("ph-config-{}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let path = dir.join("config.yml");
    let initial = Config::load(&path).unwrap();
    assert!(!initial.fold && initial.groups.is_empty());
    let raw =
        "fold: true # my switch\ngroups:\n  常用:\n    - path: x.exe\n      class: notify\n      id: 2\nfuture: keep\n";
    fs::write(&path, raw).unwrap();
    let mut cfg = Config::load(&path).unwrap();
    assert_eq!(cfg.groups["x.exe|class:notify|id:2"], "常用");
    let next = cfg.change("x.exe|class:notify|id:2", "工作").unwrap();
    fs::write(&path, "bad: [").unwrap();
    assert_eq!(cfg.commit(&path, next.clone()), Err("groups_changed"));
    assert_eq!(read(&path).unwrap(), "bad: [");
    fs::write(&path, raw).unwrap();
    cfg.commit(&path, next).unwrap();
    assert!(cfg.source.contains("# my switch") && cfg.source.contains("future: keep"));
    cfg.commit(&path, cfg.set_fold(false)).unwrap();
    assert!(!Config::load(&path).unwrap().fold);
    assert_eq!(cfg.groups["x.exe|class:notify|id:2"], "工作");
    fs::remove_file(path).unwrap();
    fs::remove_dir(dir).unwrap();
}

#[test]
fn invalid_settings() {
    for bad in [
        "fold: on",
        "fold: true\nfold: false",
        "groups: {a: [{path: x},{path: X}]}",
        "groups: {a: [{path: x,id: 1}]}",
    ] {
        assert!(Config::parse(bad.into()).is_err(), "{bad}");
    }
}
