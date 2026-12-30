use super::*;
#[test]
fn boundary_and_no_catchup() {
    let mut t = SYSTEMTIME {
        wYear: 2026,
        wMonth: 12,
        wDay: 31,
        wHour: 23,
        wMinute: 59,
        wSecond: 59,
        wMilliseconds: 999,
        ..Default::default()
    };
    let (slot, delay) = next(&t, 17);
    assert_eq!(delay, 1);
    t = SYSTEMTIME {
        wYear: 2027,
        wMonth: 1,
        wDay: 1,
        ..Default::default()
    };
    assert!(due(&t, slot));
    assert_eq!(next(&t, 10).1, 600000);
    t.wSecond = 8;
    assert!(!due(&t, slot));
    t.wHour = 20;
    t.wMinute = 9;
    assert_eq!(next(&t, 10).1, 52000);
    assert_eq!(format("HH-mm", &t).unwrap(), "20-09");
    assert_eq!(
        format("yyyy-MM-dd_hh-mm-ss-fff", &t).unwrap(),
        "2027-01-01_08-09-08-000"
    );
    for bad in ["../escape", "NUL", "HH:mm", "'open"] {
        assert!(format(bad, &t).is_err());
    }
}
