use peer::Result;
use std::{
    ffi::c_void,
    ptr::{null, null_mut},
};
use windows_sys::{
    core::{IUnknown_Vtbl, GUID},
    Win32::{
        Foundation::RECT,
        Graphics::GdiPlus::{
            GdipDisposeImage, GdipLoadImageFromFile, GdiplusShutdown, GdiplusStartup,
            GdiplusStartupInput,
        },
        System::Com::*,
    },
};

type Ptr = *mut c_void;
// Prefix of the IDesktopWallpaper vtable, in Windows SDK order.
#[repr(C)]
struct Api {
    base: IUnknown_Vtbl,
    set: unsafe extern "system" fn(Ptr, *const u16, *const u16) -> i32,
    get: unsafe extern "system" fn(Ptr, *const u16, *mut *mut u16) -> i32,
    id: unsafe extern "system" fn(Ptr, u32, *mut *mut u16) -> i32,
    count: unsafe extern "system" fn(Ptr, *mut u32) -> i32,
    rect: unsafe extern "system" fn(Ptr, *const u16, *mut RECT) -> i32,
    colors: [usize; 2],
    set_position: unsafe extern "system" fn(Ptr, i32) -> i32,
    position: unsafe extern "system" fn(Ptr, *mut i32) -> i32,
}

fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain([0]).collect()
}

unsafe fn take(p: *mut u16) -> String {
    if p.is_null() {
        return String::new();
    }
    let mut n = 0;
    while *p.add(n) != 0 {
        n += 1
    }
    let value = String::from_utf16_lossy(std::slice::from_raw_parts(p, n));
    CoTaskMemFree(p.cast());
    value
}

pub struct Monitor {
    pub id: String,
    pub rect: RECT,
    pub image: String,
}

pub struct Desktop(Ptr);

impl Drop for Desktop {
    fn drop(&mut self) {
        unsafe {
            (self.api().base.Release)(self.0);
            CoUninitialize();
        }
    }
}

impl Desktop {
    pub fn open() -> Result<Self> {
        let cls = GUID::from_u128(0xc2cf3110_460e_4fc1_b9d0_8a1c0c9cc4bd);
        let iid = GUID::from_u128(0xb92b56a9_8b55_4e14_9a89_0199bbb6f93b);
        unsafe {
            if CoInitializeEx(null(), COINIT_APARTMENTTHREADED as u32) < 0 {
                return Err("com_init");
            }
            let mut ptr = null_mut();
            if CoCreateInstance(&cls, null_mut(), CLSCTX_ALL, &iid, &mut ptr) < 0 {
                CoUninitialize();
                return Err("desktop_unavailable");
            }
            Ok(Self(ptr))
        }
    }
    fn api(&self) -> &Api {
        unsafe { &**self.0.cast::<*const Api>() }
    }
    pub fn monitors(&self) -> Result<Vec<Monitor>> {
        let api = self.api();
        let mut screens = Vec::new();
        unsafe {
            let mut count = 0;
            if (api.count)(self.0, &mut count) < 0 {
                return Err("enumeration");
            }
            for index in 0..count {
                let mut ptr = null_mut();
                if (api.id)(self.0, index, &mut ptr) < 0 {
                    return Err("monitor_id");
                }
                let id = take(ptr);
                let name = wide(&id);
                let mut rect = RECT::default();
                if (api.rect)(self.0, name.as_ptr(), &mut rect) != 0
                    || rect.left >= rect.right
                    || rect.top >= rect.bottom
                {
                    continue;
                }
                let mut path = null_mut();
                if (api.get)(self.0, name.as_ptr(), &mut path) < 0 {
                    return Err("read_wallpaper");
                }
                screens.push(Monitor {
                    id,
                    rect,
                    image: take(path),
                });
            }
        }
        screens.sort_by_key(|m| (m.rect.left, m.rect.top));
        Ok(screens)
    }
    pub fn position(&self) -> Result<i32> {
        let mut value = 0;
        if unsafe { (self.api().position)(self.0, &mut value) } < 0 {
            return Err("position");
        }
        Ok(value)
    }
    pub fn set_position(&self, position: i32) -> bool {
        unsafe { (self.api().set_position)(self.0, position) >= 0 }
    }
    pub fn set(&self, id: &str, path: &str) -> bool {
        let image = wide(path);
        unsafe {
            (self.api().set)(
                self.0,
                wide(id).as_ptr(),
                if path.is_empty() {
                    null()
                } else {
                    image.as_ptr()
                },
            ) >= 0
        }
    }
}

pub fn valid(path: &str) -> bool {
    let input = GdiplusStartupInput {
        GdiplusVersion: 1,
        SuppressExternalCodecs: 1,
        ..Default::default()
    };
    let mut token = 0;
    let mut image = null_mut();
    unsafe {
        if GdiplusStartup(&mut token, &input, null_mut()) != 0 {
            return false;
        }
        let ok = GdipLoadImageFromFile(wide(path).as_ptr(), &mut image) == 0;
        if !image.is_null() {
            GdipDisposeImage(image);
        }
        GdiplusShutdown(token);
        ok
    }
}
