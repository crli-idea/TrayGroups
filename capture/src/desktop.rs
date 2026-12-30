use crate::{schedule, settings::Config, Result};

use std::{
    fs::{self, File},
    io::Write,
    mem::size_of,
    os::windows::ffi::OsStrExt,
    path::Path,
    ptr::{null, null_mut},
};
use windows_sys::Win32::{
    Foundation::*,
    Graphics::Gdi::*,
    Storage::FileSystem::MoveFileW,
    System::{RemoteDesktop::*, StationsAndDesktops::*},
};

fn unlocked() -> bool {
    unsafe {
        let mut data = null_mut();
        let mut len = 0;
        if WTSQuerySessionInformationW(
            WTS_CURRENT_SERVER_HANDLE,
            WTS_CURRENT_SESSION,
            WTSSessionInfoEx,
            &mut data,
            &mut len,
        ) == 0
        {
            return false;
        }
        let valid = if len as usize >= size_of::<WTSINFOEXW>() && !data.is_null() {
            let info = &*data.cast::<WTSINFOEXW>();
            let s = &info.Data.WTSInfoExLevel1;
            info.Level == 1 && s.SessionState == WTSActive && s.SessionFlags == WTS_SESSIONSTATE_UNLOCK as i32
        } else {
            false
        };
        WTSFreeMemory(data.cast());
        if !valid {
            return false;
        }
        let desktop = OpenInputDesktop(0, 0, DESKTOP_READOBJECTS);
        if desktop.is_null() {
            return false;
        }
        let mut name = [0u16; 64];
        let copied = GetUserObjectInformationW(desktop, UOI_NAME, name.as_mut_ptr().cast(), 128, &mut len);
        CloseDesktop(desktop);
        copied != 0
            && name
                .iter()
                .copied()
                .take_while(|c| *c != 0)
                .eq("Default".encode_utf16())
    }
}

fn publish(tmp: &Path, path: &Path) -> Result<bool> {
    let wide = |p: &Path| p.as_os_str().encode_wide().chain([0]).collect::<Vec<_>>();
    unsafe {
        if MoveFileW(wide(tmp).as_ptr(), wide(path).as_ptr()) != 0 {
            return Ok(true);
        }
        match GetLastError() {
            ERROR_ALREADY_EXISTS | ERROR_FILE_EXISTS => Ok(false),
            _ => Err("publish"),
        }
    }
}

unsafe extern "system" fn add(_: HMONITOR, _: HDC, r: *mut RECT, ctx: LPARAM) -> i32 {
    if !r.is_null() {
        (*(ctx as *mut Vec<RECT>)).push(*r);
    }
    1
}

struct Strip {
    screen: HDC,
    mem: HDC,
    bmp: HBITMAP,
    old: HGDIOBJ,
    bits: *mut u8,
}
impl Drop for Strip {
    fn drop(&mut self) {
        unsafe {
            if !self.old.is_null() {
                SelectObject(self.mem, self.old);
            }
            if !self.bmp.is_null() {
                DeleteObject(self.bmp);
            }
            if !self.mem.is_null() {
                DeleteDC(self.mem);
            }
            if !self.screen.is_null() {
                ReleaseDC(null_mut(), self.screen);
            }
        }
    }
}
const ROWS: i32 = 32;
impl Strip {
    fn new(width: i32) -> Result<Self> {
        let header = BITMAPINFOHEADER {
            biSize: size_of::<BITMAPINFOHEADER>() as u32,
            biWidth: width,
            biHeight: -ROWS,
            biPlanes: 1,
            biBitCount: 24,
            ..Default::default()
        };
        let info = BITMAPINFO {
            bmiHeader: header,
            ..Default::default()
        };
        let mut s = Self {
            screen: null_mut(),
            mem: null_mut(),
            bmp: null_mut(),
            old: null_mut(),
            bits: null_mut(),
        };
        unsafe {
            s.screen = GetDC(null_mut());
            if s.screen.is_null() {
                return Err("screen_dc");
            }
            s.mem = CreateCompatibleDC(s.screen);
            if s.mem.is_null() {
                return Err("memory_dc");
            }
            let mut pixels = null_mut();
            s.bmp = CreateDIBSection(s.screen, &info, DIB_RGB_COLORS, &mut pixels, null_mut(), 0);
            if s.bmp.is_null() || pixels.is_null() {
                return Err("bitmap");
            }
            s.bits = pixels.cast();
            s.old = SelectObject(s.mem, s.bmp);
            if s.old.is_null() {
                return Err("select_bitmap");
            }
        }
        Ok(s)
    }

    fn render(&self, out: &mut impl Write, monitors: &[RECT], bounds: RECT, source: HDC) -> Result<()> {
        let width = (bounds.right - bounds.left) as usize;
        let stride = (width * 3 + 3) & !3;
        for y in (bounds.top..bounds.bottom).step_by(ROWS as usize) {
            let count = (bounds.bottom - y).min(ROWS);
            // Keep gaps between offset monitors black, including negative origins.
            unsafe {
                std::ptr::write_bytes(self.bits, 0, stride * count as usize);
            }
            for r in monitors {
                let top = y.max(r.top);
                let height = r.bottom.min(y + count) - top;
                if height <= 0 {
                    continue;
                }
                if unsafe {
                    BitBlt(
                        self.mem,
                        r.left - bounds.left,
                        top - y,
                        r.right - r.left,
                        height,
                        source,
                        r.left,
                        top,
                        SRCCOPY | CAPTUREBLT,
                    )
                } == 0
                {
                    return Err("screen_copy");
                }
            }
            if unsafe { GdiFlush() } == 0 {
                return Err("flush_gdi");
            }
            let bytes = unsafe { std::slice::from_raw_parts_mut(self.bits, stride * count as usize) };
            for row in bytes.chunks_exact_mut(stride) {
                let rgb = &mut row[..width * 3];
                for pixel in rgb.as_chunks_mut::<3>().0 {
                    pixel.swap(0, 2)
                }
                out.write_all(rgb).map_err(|_| "png_data")?;
            }
        }
        Ok(())
    }
}

fn png(file: &File) -> Result<(i32, i32)> {
    let mut monitors = Vec::<RECT>::new();
    if unsafe {
        EnumDisplayMonitors(
            null_mut(),
            null(),
            Some(add),
            (&mut monitors as *mut Vec<RECT>) as isize,
        )
    } == 0
        || monitors.is_empty()
    {
        return Err("no_monitors");
    }
    encode(file, &monitors, None)
}
fn encode(file: impl Write, monitors: &[RECT], source: Option<HDC>) -> Result<(i32, i32)> {
    let bounds = union(monitors);
    let width = bounds.right - bounds.left;
    let height = bounds.bottom - bounds.top;
    if !(1..=65536).contains(&width) || !(1..=65536).contains(&height) {
        return Err("desktop_bounds");
    }
    let mut encoder = png::Encoder::new(file, width as u32, height as u32);
    encoder.set_color(png::ColorType::Rgb);
    encoder.set_compression(png::Compression::Fast);
    encoder.set_filter(png::FilterType::Sub);
    let mut writer = encoder.write_header().map_err(|_| "png_header")?;
    let mut stream = writer.stream_writer().map_err(|_| "png_stream")?;
    let strip = Strip::new(width)?;
    strip.render(&mut stream, monitors, bounds, source.unwrap_or(strip.screen))?;
    stream.finish().map_err(|_| "png_finish")?;
    writer.finish().map_err(|_| "png_end")?;
    Ok((width, height))
}
fn union(monitors: &[RECT]) -> RECT {
    let mut bounds = monitors[0];
    for r in monitors {
        bounds.left = bounds.left.min(r.left);
        bounds.top = bounds.top.min(r.top);
        bounds.right = bounds.right.max(r.right);
        bounds.bottom = bounds.bottom.max(r.bottom);
    }
    bounds
}

// Publish only a complete PNG. Two manual captures in the same minute must coexist.
pub fn save(cfg: &Config) -> Result<String> {
    if !unlocked() {
        return Err("桌面不可用，已跳过截图。");
    }
    let t = crate::now();
    let stem = schedule::format(&cfg.settings.file_name_format, &t)?;
    let dir = cfg.directory().join(schedule::format("yyyy-MM-dd", &t)?);
    fs::create_dir_all(&dir).map_err(|_| "无法创建截图目录。")?;
    let tmp = dir.join(format!(
        ".capture-{}-{}-{}.tmp",
        std::process::id(),
        t.wSecond,
        t.wMilliseconds
    ));
    let file = File::create_new(&tmp).map_err(|_| "无法创建截图文件。")?;
    let result = (|| {
        let (w, h) = png(&file).map_err(|_| "无法读取桌面或写入 PNG。")?;
        file.sync_all().map_err(|_| "无法写入截图。")?;
        drop(file);
        if !unlocked() {
            return Err("桌面不可用，已跳过截图。");
        }
        for i in 1..=9999 {
            let name = if i == 1 {
                format!("{stem}.png")
            } else {
                format!("{stem}_{i}.png")
            };
            if publish(&tmp, &dir.join(&name)).map_err(|_| "无法保存图片。")? {
                return Ok(format!("已保存  {name}    {w} × {h}"));
            }
        }
        Err("同名图片过多，请更改文件名格式。")
    })();
    if result.is_err() {
        let _ = fs::remove_file(tmp);
    }
    result
}
pub fn open(dir: &Path) -> Result<()> {
    fs::create_dir_all(dir).map_err(|_| "无法创建目录。")?;
    let path: Vec<_> = dir.as_os_str().encode_wide().chain([0]).collect();
    let result =
        unsafe { windows_sys::Win32::UI::Shell::ShellExecuteW(null_mut(), null(), path.as_ptr(), null(), null(), 1) };
    if result as isize <= 32 {
        return Err("无法打开目录。");
    }
    Ok(())
}

#[cfg(test)]
#[path = "../test/desktop.rs"]
mod tests;
