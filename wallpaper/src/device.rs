use crate::desktop::Monitor;
use native_dialog::wide;
use std::{
    collections::HashMap,
    ptr::{null, null_mut},
};
use windows_sys::{
    core::w,
    Win32::{Graphics::Gdi::*, System::Registry::*, UI::WindowsAndMessaging::EDD_GET_DEVICE_INTERFACE_NAME},
};

#[derive(Default, Debug)]
pub struct Device {
    pub key: String,
    pub name: String,
    pub native: (i32, i32),
    pub adapter: String,
    pub degrees: Option<u32>,
}

fn text(s: &[u16]) -> String {
    String::from_utf16_lossy(&s[..s.iter().position(|x| *x == 0).unwrap_or(s.len())])
}

fn devices(parent: *const u16) -> impl Iterator<Item = DISPLAY_DEVICEW> {
    (0..)
        .map_while(move |i| {
            let mut d = DISPLAY_DEVICEW {
                cb: size_of::<DISPLAY_DEVICEW>() as u32,
                ..Default::default()
            };
            (unsafe { EnumDisplayDevicesW(parent, i, &mut d, EDD_GET_DEVICE_INTERFACE_NAME) } != 0).then_some(d)
        })
        .filter(|d| d.StateFlags & DISPLAY_DEVICE_ACTIVE != 0)
}

pub fn adapters() -> HashMap<String, String> {
    let mut result = HashMap::new();
    for a in devices(null()) {
        let mut list = devices(a.DeviceName.as_ptr());
        if let Some(d) = list.next() {
            // A mirrored source cannot be rotated independently.
            if list.next().is_none() {
                result.insert(text(&d.DeviceID).to_ascii_lowercase(), text(&a.DeviceName));
            }
        }
    }
    result
}

pub fn read(id: &str) -> Device {
    let parts: Vec<_> = id.trim_start_matches(r"\\?\").split('#').collect();
    let mut fallback = Device {
        key: format!("path:{}", id.to_ascii_lowercase()),
        name: "显示器".into(),
        ..Default::default()
    };
    if parts.len() != 4 || !parts[0].eq_ignore_ascii_case("DISPLAY") {
        return fallback;
    }
    fallback.name = parts[1].into();
    let key = wide(&format!(
        r"SYSTEM\CurrentControlSet\Enum\DISPLAY\{}\{}\Device Parameters",
        parts[1], parts[2]
    ));
    let mut data = [0u8; 32768];
    let mut len = data.len() as u32;
    let code = unsafe {
        RegGetValueW(
            HKEY_LOCAL_MACHINE,
            key.as_ptr(),
            w!("EDID"),
            RRF_RT_REG_BINARY,
            null_mut(),
            data.as_mut_ptr().cast(),
            &mut len,
        )
    };
    if code == 0 && len >= 128 {
        decode(&data[..128], parts[1], &mut fallback);
    }
    fallback
}

fn decode(b: &[u8], model: &str, d: &mut Device) {
    if b[..8] != [0, 255, 255, 255, 255, 255, 255, 0] || b.iter().fold(0u8, |a, c| a.wrapping_add(*c)) != 0 {
        return;
    }
    let mut serial = String::new();
    for block in b[54..126].as_chunks::<18>().0 {
        if block[..2] != [0, 0] {
            if d.native == (0, 0) {
                let pixels = |i: usize| i32::from(block[i]) + 256 * i32::from(block[i + 2] >> 4);
                d.native = (pixels(2), pixels(5));
            }
            continue;
        }
        let s = String::from_utf8_lossy(&block[5..]);
        let value = s.trim_matches(|c: char| c.is_control() || c.is_whitespace());
        if value.is_empty() || value.chars().any(char::is_control) {
            continue;
        }
        match block[3] {
            252 => d.name = value.to_owned(),
            255 if value.chars().any(|c| c.is_ascii_alphanumeric() && c != '0') => serial = value.to_owned(),
            _ => (),
        }
    }
    let number = u32::from_le_bytes([b[12], b[13], b[14], b[15]]);
    if serial.is_empty() && !matches!(number, 0 | u32::MAX) {
        serial = format!("{number:08X}");
    }
    if !serial.is_empty() {
        d.key = format!("{}:{}", model.to_ascii_uppercase(), serial);
    }
}

pub fn unique(screens: &mut Vec<Monitor>) {
    let mut counts = HashMap::new();
    for m in screens.iter().filter(|m| m.online) {
        *counts.entry(m.device.key.clone()).or_insert(0) += 1;
    }
    screens.retain(|m| m.online || !counts.contains_key(&m.device.key));
    for m in screens.iter_mut() {
        if counts.get(&m.device.key).is_some_and(|n| *n > 1) {
            m.device.key = format!("path:{}", m.id.to_ascii_lowercase());
        }
    }
    screens.sort_by_key(|m| (!m.online, m.rect.left, m.rect.top));
    let mut seen = std::collections::HashSet::new();
    screens.retain(|m| seen.insert(m.device.key.clone()));
}
