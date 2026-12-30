use crate::{device, rotation, Result};
use native_dialog::wide;
use std::{
    ffi::c_void,
    ptr::{null, null_mut},
};
use windows_sys::{
    core::{IUnknown_Vtbl, GUID},
    Win32::{Foundation::RECT, System::Com::*},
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
    pub online: bool,
    pub device: device::Device,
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
                return Err("无法初始化桌面服务。");
            }
            let mut ptr = null_mut();
            if CoCreateInstance(&cls, null_mut(), CLSCTX_ALL, &iid, &mut ptr) < 0 {
                CoUninitialize();
                return Err("壁纸服务不可用。");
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
        let mut adapters = device::adapters();
        unsafe {
            let mut count = 0;
            if (api.count)(self.0, &mut count) < 0 {
                return Err("无法枚举显示器。");
            }
            for index in 0..count {
                let mut ptr = null_mut();
                if (api.id)(self.0, index, &mut ptr) < 0 {
                    return Err("无法获取显示器标识。");
                }
                let id = take(ptr);
                if id.is_empty() {
                    return Err("显示器没有可用的设备标识。");
                }
                let name = wide(&id);
                let mut rect = RECT::default();
                let result = (api.rect)(self.0, name.as_ptr(), &mut rect);
                // Windows can return E_FAIL as well as S_FALSE for detached displays.
                let online = result == 0 && rect.left < rect.right && rect.top < rect.bottom;
                let mut device = device::read(&id);
                if online {
                    if let Some(name) = adapters.remove(&id.to_ascii_lowercase()) {
                        device.degrees = rotation::current(&name);
                        device.adapter = name;
                    }
                } else if device.native.0 > 0 && device.native.1 > 0 && !device.key.starts_with("path:") {
                    rect = RECT {
                        right: device.native.0,
                        bottom: device.native.1,
                        ..Default::default()
                    };
                } else {
                    continue;
                }
                let mut path = null_mut();
                if (api.get)(self.0, name.as_ptr(), &mut path) < 0 && online {
                    return Err("无法读取当前壁纸。");
                }
                screens.push(Monitor {
                    online,
                    device,
                    id,
                    rect,
                    image: take(path),
                });
            }
        }
        device::unique(&mut screens);
        if !screens.iter().any(|m| m.online)
            || screens.iter().filter(|m| m.online).count()
                != unsafe {
                    windows_sys::Win32::UI::WindowsAndMessaging::GetSystemMetrics(
                        windows_sys::Win32::UI::WindowsAndMessaging::SM_CMONITORS,
                    )
                } as usize
        {
            return Err("显示器状态不完整，请重新读取。");
        }
        Ok(screens)
    }
    pub fn position(&self) -> Result<i32> {
        let mut value = 0;
        if unsafe { (self.api().position)(self.0, &mut value) } < 0 {
            return Err("无法读取壁纸布局。");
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
                if path.is_empty() { null() } else { image.as_ptr() },
            ) >= 0
        }
    }
}
