use group_kit::{
    page::{position, Page},
    ui::windows::*,
    Host, Result,
};
const TITLE: &str = "PlugHelm · 安装与更新";
pub fn focus() -> bool {
    unsafe {
        use windows_sys::Win32::UI::WindowsAndMessaging::*;
        let h = FindWindowW(wide("PlugHelm.View").as_ptr(), wide(TITLE).as_ptr());
        if h.is_null() {
            return false;
        }
        ShowWindow(h, SW_RESTORE);
        SetForegroundWindow(h);
        true
    }
}
fn screen(host: &Host) -> Result<()> {
    if focus() {
        return Ok(());
    }
    let w = Window::new(TITLE, 700, 570)?;
    group_kit::style::attach(&w);
    position(&w, host, "update", false);
    let mut page = Page::new(&w, host)?;
    let (width, height) = w.size();
    page.layout(&w, 24, 22, width - 48, height - 42);
    w.show();
    while let Some((id, c)) = w.next() {
        let (width, height) = w.size();
        match id {
            CLOSE => break,
            RESIZE => page.layout(&w, 24, 22, width - 48, height - 42),
            _ => {
                if let Err(e) = page.event(&w, host, id, c) {
                    text(w.get(420), &e)
                }
            }
        }
    }
    position(&w, host, "update", true);
    Ok(())
}
pub fn open(host: &Host) {
    if let Err(e) = screen(host) {
        notify(std::ptr::null_mut(), &e)
    }
}
