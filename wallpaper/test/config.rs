use super::*;

fn example(source: &str) -> Config {
    Config {
        home: PathBuf::new(),
        source: source.into(),
        settings: Settings::parse(source).unwrap(),
    }
}

#[test]
fn comments_names_and_unknown_fields_survive() {
    let c=example("# heading\ndefaults:\n  wallpaper_mode: keep # layout\n  apply_on_startup: false\nmonitors:\n  \"ABC:sample\":\n    name: Office # mine\n    extra: 25\n    rotation: 90 # angle\n    wallpaper: resources/one.png\nfuture: 3\n");
    let mut next = c.settings.clone();
    next.defaults.wallpaper_mode = Mode::Fit;
    next.defaults.apply_on_startup = true;
    let p = next.monitors.get_mut("ABC:sample").unwrap();
    p.rotation = None;
    p.name = "桌面 #1".into();
    p.wallpaper = None;
    let text = c.render(&next).unwrap();
    for expected in ["# heading", "# layout", "# mine", "# angle", "extra: 25", "future: 3"] {
        assert!(text.contains(expected), "{text}");
    }
}

#[test]
fn add_screen_and_keep_unedited_fields() {
    for source in [
        "# keep\nfuture: 123\n",
        "defaults: {}\nmonitors: {}\n",
        "monitors:\n  \"OTHER:1\":\n    name: top\n",
    ] {
        let c = example(source);
        let mut next = c.settings.clone();
        next.defaults.apply_on_startup = true;
        next.monitors.insert(
            r"path:\\?\display#test".into(),
            Profile {
                name: "本机".into(),
                rotation: Some(0),
                wallpaper: Some("resources/a.jpg".into()),
            },
        );
        let text = c.render(&next).unwrap();
        assert_eq!(Settings::parse(&text).unwrap(), next);
    }
}
#[test]
fn invalid_values_are_not_silently_accepted() {
    for s in [
        "defaults: {wallpaper_mode: full}",
        "monitors: {a: {rotation: 45}}",
        "monitors: {a: {wallpaper: ../missing}}",
        "monitors: {a: {rotation: 0, rotation: 90}}",
        "monitors: {a: old.jpg}",
    ] {
        assert!(Settings::parse(s).is_err(), "{s}");
    }
}
