use super::*;
#[test]
fn current_desktop() {
    use windows_sys::Win32::UI::HiDpi::*;
    unsafe {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    let desk = desktop::Desktop::open().unwrap();
    let screens = desk.monitors().unwrap();
    assert!(!screens.is_empty());
    for m in &screens {
        if m.online && m.device.degrees.is_some() {
            let before = m.device.degrees.unwrap_or_default();
            let mut settings = config::Settings::default();
            settings.edit(m).rotation = Some((before + 90) % 360);
            println!(
                "90 degree driver preflight {:?}",
                rotation::plan(&screens, &settings).map(|v| v.len())
            );
            assert_eq!(rotation::current(&m.device.adapter), Some(before));
        }
        let r = m.rect;
        println!(
            "{} online={} hardware={} angle={:?}",
            m.device.name,
            m.online,
            !m.device.key.starts_with("path:"),
            m.device.degrees
        );
        println!(
            "{}x{}, id length {}, image file {}, layout {}",
            r.right - r.left,
            r.bottom - r.top,
            m.id.len(),
            std::path::Path::new(&m.image).is_file(),
            desk.position().unwrap()
        );
    }
}
