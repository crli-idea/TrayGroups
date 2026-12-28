use super::*;
pub fn open(host: Host, key: String) {
    gpui_kit::application()
        .with_assets(gpui_kit::assets::Assets)
        .run(move |cx| {
            gpui_kit::init(cx);
            let directory = host.0.join("data/control");
            let file = directory.join("workbench.json");
            let bounds = std::fs::read(&file)
                .ok()
                .and_then(|d| serde_json::from_slice::<[f32; 4]>(&d).ok())
                .map(|[x, y, b, h]| Bounds::new(point(px(x), px(y)), size(px(b), px(h))))
                .filter(|r| {
                    r.size.width >= px(980.)
                        && r.size.height >= px(580.)
                        && cx.displays().iter().any(|d| d.bounds().contains(&r.center()))
                })
                .unwrap_or_else(|| Bounds::centered(None, size(px(1192.), px(742.)), cx));
            let options = WindowOptions {
                window_bounds: Some(WindowBounds::Windowed(bounds)),
                window_min_size: Some(size(px(980.), px(580.))),
                ..Default::default()
            };
            let task = gpui_kit::open_window(options, cx, move |w, cx| {
                w.on_window_should_close(cx, move |w, _| {
                    let b = w.window_bounds().get_bounds();
                    let value = json!([
                        f32::from(b.origin.x),
                        f32::from(b.origin.y),
                        f32::from(b.size.width),
                        f32::from(b.size.height)
                    ]);
                    if let Err(e) =
                        std::fs::create_dir_all(&directory).and_then(|_| std::fs::write(&file, value.to_string()))
                    {
                        eprintln!("window position: {e}")
                    }
                    true
                });
                w.set_window_title("PlugHelm · 插件管理");
                cx.new(|cx| Desk::new(host, key, w, cx))
            });
            cx.spawn(async move |cx| {
                if let Err(e) = task.await {
                    eprintln!("window: {e}");
                    cx.update(|cx| cx.quit());
                }
            })
            .detach();
            cx.on_window_closed(|cx, _| {
                if cx.windows().is_empty() {
                    cx.quit()
                }
            })
            .detach();
        });
}
