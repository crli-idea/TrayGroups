use super::*;
use crate::device::{unique, Device};
use std::cell::RefCell;
use windows_sys::Win32::Foundation::RECT;

fn monitor(id: &str) -> Monitor {
    Monitor {
        id: id.into(),
        online: true,
        device: Device {
            key: format!("Model:{id}"),
            degrees: Some(0),
            ..Default::default()
        },
        rect: RECT {
            right: 1920,
            bottom: 1080,
            ..Default::default()
        },
        image: format!("{id}.jpg"),
    }
}

#[test]
fn hardware_id_not_index_or_size() {
    let a = monitor("A");
    let mut b = monitor("B");
    let mut cfg = Settings::default();
    cfg.edit(&a).wallpaper = Some("one.jpg".into());
    cfg.edit(&b).rotation = Some(90);
    assert_eq!(cfg.selected(&a), Some("one.jpg"));
    assert_eq!(cfg.selected(&b), None);
    b.id = "new port".into();
    assert_eq!(cfg.rotation(&b), Some(90));
    assert_eq!(cfg.rotation(&a), None);
    let unknown = monitor("C");
    assert_eq!(cfg.selected(&unknown), None);
    assert_eq!(cfg.rotation(&unknown), None);
}

#[test]
fn duplicate_serial_and_detached_history() {
    let mut pair = vec![monitor("A"), monitor("B")];
    pair[1].device.key = pair[0].device.key.clone();
    unique(&mut pair);
    assert!(pair.iter().all(|m| m.device.key.starts_with("path:")));
    assert_ne!(pair[0].device.key, pair[1].device.key);
    let mut history = vec![monitor("A"), monitor("B")];
    history[0].online = false;
    history[1].device.key = history[0].device.key.clone();
    unique(&mut history);
    assert_eq!(history.len(), 1);
    assert!(history[0].online);
}

#[derive(Default)]
struct Mock(RefCell<Vec<String>>);
impl Target for Mock {
    fn position(&self, n: i32) -> bool {
        self.0.borrow_mut().push(n.to_string());
        true
    }
    fn set(&self, id: &str, file: &str) -> bool {
        self.0.borrow_mut().push(format!("{id}:{file}"));
        id != "B"
    }
}

#[test]
fn second_screen_failure_restores_first_and_layout() {
    let desk = Mock::default();
    let s = Session {
        config: Config::load(Path::new("test/sample")).unwrap(),
        screens: vec![monitor("A"), monitor("B")],
    };
    assert!(s.apply_to(&desk, 2, 4, &[(0, "x".into()), (1, "y".into())]).is_err());
    assert_eq!(desk.0.into_inner(), ["4", "A:x", "B:y", "A:A.jpg", "2"]);
}

#[test]
fn offline_is_not_an_apply_target() {
    let mut screen = monitor("A");
    screen.online = false;
    let session = Session {
        config: Config::load(Path::new("test/sample")).unwrap(),
        screens: vec![screen],
    };
    let mut cfg = Settings::default();
    let p = cfg.edit(&session.screens[0]);
    p.wallpaper = Some("missing.jpg".into());
    p.rotation = Some(90);
    assert!(session.plan(&cfg, false).unwrap().is_empty());
    assert!(rotation::plan(&session.screens, &cfg).unwrap().is_empty());
    assert!(check(0, &cfg, &[], &session.screens).is_err());
}
