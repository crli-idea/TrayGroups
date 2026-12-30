use crate::{image::Image, Result};
use std::{
    fs::{self, File},
    io::{self, Read, Seek},
    path::{Path, PathBuf},
};

// Pending copies belong to this save only. Never replace or delete an existing picture.
pub struct Imports<'a> {
    home: &'a Path,
    created: Vec<PathBuf>,
}
impl Drop for Imports<'_> {
    fn drop(&mut self) {
        for path in &self.created {
            let _ = fs::remove_file(path);
        }
    }
}
impl<'a> Imports<'a> {
    pub fn new(home: &'a Path) -> Self {
        Self { home, created: vec![] }
    }
    pub fn commit(&mut self) {
        self.created.clear();
    }
    pub fn copy(&mut self, path: &str) -> Result<String> {
        let (w, h) = Image::open(path)?.size()?;
        let dir = self.home.join("resources");
        let error = "无法保存到 resources，请检查目录和权限。";
        fs::create_dir_all(&dir).map_err(|_| error)?;
        if !fs::symlink_metadata(&dir).is_ok_and(|m| m.is_dir() && !m.is_symlink()) {
            return Err(error);
        }
        let mut source = File::open(path).map_err(|_| "无法读取原图。")?;
        let mut head = [0; 8];
        source.read_exact(&mut head).map_err(|_| "无法读取图片格式。")?;
        let ext = match head {
            [255, 216, 255, ..] => "jpg",
            [137, 80, 78, 71, 13, 10, 26, 10] => "png",
            [66, 77, ..] => "bmp",
            _ => return Err("请选择 JPG、PNG 或 BMP 图片。"),
        };
        for i in 1..=999 {
            let suffix = if i == 1 { String::new() } else { format!("_{i}") };
            let name = format!("resources/wallpaper_{w}x{h}{suffix}.{ext}");
            let dest = self.home.join(&name);
            source.rewind().map_err(|_| error)?;
            match File::create_new(&dest) {
                Ok(mut output) => {
                    self.created.push(dest);
                    io::copy(&mut source, &mut output)
                        .and_then(|_| output.sync_all())
                        .map_err(|_| error)?;
                    return Ok(name);
                }
                Err(e) if e.kind() == io::ErrorKind::AlreadyExists => {
                    if fs::symlink_metadata(&dest).is_ok_and(|m| m.is_file())
                        && identical(&mut source, &dest).map_err(|_| error)?
                    {
                        return Ok(name);
                    }
                }
                Err(_) => return Err(error),
            }
        }
        Err("同尺寸图片过多，无法继续导入。")
    }
}
fn identical(source: &mut File, path: &Path) -> io::Result<bool> {
    let mut other = File::open(path)?;
    if source.metadata()?.len() != other.metadata()?.len() {
        return Ok(false);
    }
    let mut a = [0u8; 16384];
    let mut b = [0u8; 16384];
    loop {
        let n = source.read(&mut a)?;
        if n == 0 {
            return Ok(true);
        }
        other.read_exact(&mut b[..n])?;
        if a[..n] != b[..n] {
            return Ok(false);
        }
    }
}
