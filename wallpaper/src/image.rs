use crate::Result;
use native_dialog::wide;
use std::ptr::null_mut;
use windows_sys::Win32::Graphics::{
    Gdi::*,
    GdiPlus::{
        GdipCreateHBITMAPFromBitmap, GdipDisposeImage, GdipGetImageHeight, GdipGetImageThumbnail, GdipGetImageWidth,
        GdipLoadImageFromFile, GdiplusShutdown, GdiplusStartup, GdiplusStartupInput, GpImage,
    },
};

pub struct Image {
    token: usize,
    raw: *mut GpImage,
}
impl Drop for Image {
    fn drop(&mut self) {
        unsafe {
            if !self.raw.is_null() {
                GdipDisposeImage(self.raw);
            }
            GdiplusShutdown(self.token);
        }
    }
}

impl Image {
    pub fn open(path: &str) -> Result<Self> {
        let options = GdiplusStartupInput {
            GdiplusVersion: 1,
            SuppressExternalCodecs: 1,
            ..Default::default()
        };
        let mut token = 0;
        unsafe {
            if GdiplusStartup(&mut token, &options, null_mut()) != 0 {
                return Err("无法启动图像服务。");
            }
            let mut image = Self { token, raw: null_mut() };
            if GdipLoadImageFromFile(wide(path).as_ptr(), &mut image.raw) != 0 {
                return Err("图片不存在或无法解码，请重新选择。");
            }
            Ok(image)
        }
    }

    pub fn size(&self) -> Result<(u32, u32)> {
        let (mut w, mut h) = (0, 0);

        unsafe {
            if GdipGetImageWidth(self.raw, &mut w) != 0 || GdipGetImageHeight(self.raw, &mut h) != 0 || w == 0 || h == 0
            {
                return Err("无法读取图片尺寸。");
            }
        }
        Ok((w, h))
    }

    pub fn thumbnail(&self, width: u32, height: u32) -> Result<HBITMAP> {
        let (w, h) = self.size()?;
        let (mut bitmap, mut thumb) = (null_mut(), null_mut());
        unsafe {
            let ratio = (width as f64 / w as f64).min(height as f64 / h as f64);
            let scale = |v| ((v as f64 * ratio) as u32).max(1);
            if GdipGetImageThumbnail(self.raw, scale(w), scale(h), &mut thumb, 0, null_mut()) != 0 {
                return Err("无法生成缩略图。");
            }
            let result = GdipCreateHBITMAPFromBitmap(thumb.cast(), &mut bitmap, 0xffefefef);
            GdipDisposeImage(thumb);
            if result != 0 {
                return Err("无法创建预览。");
            }
            Ok(bitmap)
        }
    }
}
