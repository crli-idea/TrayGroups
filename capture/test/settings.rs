use super::*;
#[test]
fn settings_validation() {
    let mut cfg: Settings = serde_yaml_ng::from_str("enabled: false").unwrap();
    assert!(!cfg.enabled);
    assert_eq!(cfg.interval_minutes, 10);
    assert_eq!(cfg.file_name_format, "HH-mm");
    for dir in ["", "..", r"C:shots", r"\\other\share", "app/out", "folder/../../other"] {
        cfg.output_directory = dir.into();
        assert!(cfg.validate(&crate::now()).is_err(), "{dir}");
    }
    cfg.output_directory = r"C:\备注\Screenshots".into();
    assert!(cfg.validate(&crate::now()).is_ok());
    for minutes in [0, 1441] {
        cfg.interval_minutes = minutes;
        assert!(cfg.validate(&crate::now()).is_err());
    }
    assert!(serde_yaml_ng::from_str::<Settings>("enabled: true\nenabled: false").is_err());
}
