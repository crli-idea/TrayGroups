use super::*;

#[test]
fn nested_menus_are_built_from_the_catalog() {
    let repo = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).parent().unwrap();
    let dir = repo.join("target/test").join(format!("menus-{}", std::process::id()));
    let root = Group {
        groups: group_kit::groups::defaults(&repo.join("collections")).unwrap(),
        ..Default::default()
    };
    let mut rows = vec![];
    for p in root.members() {
        let dst = dir.join("plugins").join(&p);
        std::fs::create_dir_all(&dst).unwrap();
        std::fs::copy(repo.join(&p).join("ui.yml"), dst.join("ui.yml")).unwrap();
        let manifest: Value =
            serde_yaml_ng::from_str(&std::fs::read_to_string(repo.join(&p).join("plugin.yml")).unwrap()).unwrap();
        rows.push(json!({"id":p,"installed":manifest,"enabled":p!="capture","state":"ready"}));
    }
    let mut actions = Actions {
        host: Host(dir.clone()),
        rows,
        allowed: json!(["*"]),
        calls: vec![],
    };
    let popup = Popup::new();
    actions.fill(&popup, &root);
    unsafe {
        let tools = GetSubMenu(popup.0, 0);
        let desktop = GetSubMenu(GetSubMenu(popup.0, 1), 0);
        let capture = GetSubMenu(desktop, 1);
        assert_eq!(GetMenuItemCount(tools), 3);
        assert_eq!(GetMenuItemCount(capture), 5);
        assert_eq!(actions.calls[GetMenuItemID(tools, 2) as usize - FIRST].1, "update.open");
        assert_eq!(
            actions.calls[GetMenuItemID(capture, 0) as usize - FIRST].1,
            "capture.now"
        );
        assert_ne!(GetMenuState(capture, 0, MF_BYPOSITION) & MF_GRAYED, 0);
    }
    std::fs::remove_dir_all(dir).unwrap();
}
