//! Explorer's private x64 notification snapshot supplies GUIDs that toolbar
//! buttons lack. If registration fails, do not infer writable addresses.
use crate::{
    identity::Identity,
    shell::{self, Icon},
};
use std::{
    ffi::c_void,
    ptr::null_mut,
    sync::atomic::{AtomicU32, Ordering},
};
use windows_sys::{
    core::{IID_IUnknown, IUnknown_Vtbl, GUID},
    Win32::{
        Foundation::*,
        System::{Com::*, Environment::ExpandEnvironmentStringsW},
        UI::Shell::SHGetKnownFolderPath,
    },
};

type Ptr = *mut c_void;
const SERVICE: GUID = GUID::from_u128(0x25dead04_1eac_4911_9e3a_ad0a4ab560fd);
const API: GUID = GUID::from_u128(0xd133ce13_3537_48ba_93a7_afcd5d2053b4);
const SINK: GUID = GUID::from_u128(0xd782ccba_afb0_43f1_94db_fda3779eaccb);
#[repr(C)]
struct Service {
    base: IUnknown_Vtbl,
    subscribe: unsafe extern "system" fn(Ptr, Ptr, *mut u32) -> i32,
    unsubscribe: unsafe extern "system" fn(Ptr, u32) -> i32,
}
#[repr(C)]
struct Entry {
    path: *const u16,
    tip: *const u16,
    _image: Ptr,
    owner: HWND,
    _preference: u32,
    id: u32,
    guid: GUID,
}
#[repr(C)]
struct Sink {
    base: IUnknown_Vtbl,
    notify: unsafe extern "system" fn(Ptr, u32, *const Entry) -> i32,
}
struct Record {
    owner: usize,
    id: u32,
    path: String,
    label: String,
    guid: Option<String>,
}
#[repr(C)]
struct Collector {
    vtable: *const Sink,
    refs: AtomicU32,
    items: Vec<Record>,
}
fn number(g: &GUID) -> u128 {
    (g.data1 as u128) << 96 | (g.data2 as u128) << 80 | (g.data3 as u128) << 64 | u64::from_be_bytes(g.data4) as u128
}
unsafe extern "system" fn query(this: Ptr, iid: *const GUID, out: *mut Ptr) -> i32 {
    if out.is_null() || iid.is_null() {
        return E_POINTER;
    }
    *out = null_mut();
    if ![number(&IID_IUnknown), number(&SINK)].contains(&number(&*iid)) {
        return E_NOINTERFACE;
    }
    *out = this;
    add(this);
    S_OK
}
unsafe extern "system" fn add(this: Ptr) -> u32 {
    (*this.cast::<Collector>()).refs.fetch_add(1, Ordering::SeqCst) + 1
}
unsafe extern "system" fn release(this: Ptr) -> u32 {
    let n = (*this.cast::<Collector>()).refs.fetch_sub(1, Ordering::SeqCst) - 1;
    if n == 0 {
        drop(Box::from_raw(this.cast::<Collector>()));
    }
    n
}
unsafe fn text(p: *const u16) -> String {
    if p.is_null() {
        return String::new();
    }
    let mut n = 0;
    while n < 32768 && *p.add(n) != 0 {
        n += 1;
    }
    String::from_utf16_lossy(std::slice::from_raw_parts(p, n))
}
unsafe extern "system" fn collect(this: Ptr, _event: u32, item: *const Entry) -> i32 {
    let Some(item) = item.as_ref() else {
        return E_POINTER;
    };
    let g = number(&item.guid);
    let guid = (g != 0).then(|| {
        format!(
            "{:08x}-{:04x}-{:04x}-{:04x}-{:012x}",
            item.guid.data1,
            item.guid.data2,
            item.guid.data3,
            (g >> 48) as u16,
            g & 0xffffffffffff
        )
    });
    let r = Record {
        owner: item.owner as u32 as i32 as isize as usize,
        id: item.id,
        path: text(item.path),
        label: text(item.tip),
        guid,
    };
    (*this.cast::<Collector>()).items.push(r);
    S_OK
}
static TABLE: Sink = Sink {
    base: IUnknown_Vtbl {
        QueryInterface: query,
        AddRef: add,
        Release: release,
    },
    notify: collect,
};
unsafe fn snapshot() -> Option<Vec<Record>> {
    let mut server = null_mut();
    if CoCreateInstance(&SERVICE, null_mut(), CLSCTX_LOCAL_SERVER, &API, &mut server) < 0 {
        return None;
    }
    let api = &**server.cast::<*const Service>();
    let receiver = Box::into_raw(Box::new(Collector {
        vtable: &TABLE,
        refs: AtomicU32::new(1),
        items: vec![],
    }));
    let mut cookie = 0;
    let ok = (api.subscribe)(server, receiver.cast(), &mut cookie) >= 0 && (api.unsubscribe)(server, cookie) >= 0;
    let records = std::mem::take(&mut (*receiver).items);
    release(receiver.cast());
    (api.base.Release)(server);
    ok.then_some(records)
}
fn expand(value: &str) -> String {
    let input: Vec<_> = value.encode_utf16().chain([0]).collect();
    let needed = unsafe { ExpandEnvironmentStringsW(input.as_ptr(), null_mut(), 0) };
    if needed == 0 {
        return value.to_owned();
    }
    let mut output = vec![0; needed as usize];
    let written = unsafe { ExpandEnvironmentStringsW(input.as_ptr(), output.as_mut_ptr(), needed) };
    if written == 0 {
        value.to_owned()
    } else {
        String::from_utf16_lossy(&output[..written.saturating_sub(1) as usize])
    }
}

fn normalize(value: String) -> String {
    let mut value = value.replace('/', "\\");
    if let Some(tail) = value.strip_prefix(r"\SystemRoot\") {
        if let Ok(root) = std::env::var("SystemRoot") {
            value = format!(r"{}\{}", root.trim_end_matches(['\\', '/']), tail);
        }
    }
    for prefix in [r"\??\", r"\\?\"] {
        if let Some(tail) = value.strip_prefix(prefix) {
            value = tail.to_owned();
            break;
        }
    }
    value.to_lowercase()
}

fn path(s: &str) -> String {
    let expanded = expand(s);
    if expanded.starts_with('{') && expanded.contains('}') {
        let (prefix, tail) = expanded.split_once('}').unwrap();
        let mut folder = null_mut();
        let mut id = GUID::default();
        let p: Vec<_> = format!("{prefix}}}\0").encode_utf16().collect();
        unsafe {
            if CLSIDFromString(p.as_ptr(), &mut id) >= 0 && SHGetKnownFolderPath(&id, 0, null_mut(), &mut folder) >= 0 {
                let dir = text(folder);
                CoTaskMemFree(folder.cast());
                return normalize(format!("{dir}{tail}"));
            }
        }
    }
    normalize(expanded)
}
pub fn verify(icons: &mut [Icon], journal: &[Identity]) {
    let snapshot = unsafe { snapshot() };
    for icon in icons {
        let id = &mut icon.identity;
        let mut matches = snapshot
            .iter()
            .flatten()
            .filter(|r| r.owner == id.window && r.id == id.id);
        if let Some(r) = matches.next() {
            let same_path = path(&r.path) == id.path;
            let same_record = same_path && !matches.any(|other| other.guid != r.guid || path(&other.path) != id.path);
            if !same_record {
                if snapshot.is_some() && matches!(shell::locate(id), S_OK | S_FALSE) {
                    icon.verified = true;
                }
                continue;
            }
            id.guid = r.guid.clone();
            icon.label = r.label.trim().to_owned();
            icon.verified = true;
        } else if icon.hidden {
            // Reuse the address only for a previously verified lifetime we own.
            if let Some(old) = journal.iter().find(|old| {
                Identity {
                    guid: old.guid.clone(),
                    ..id.clone()
                } == **old
            }) {
                id.guid = old.guid.clone();
                icon.verified = true;
            }
        } else if snapshot.is_some() && matches!(shell::locate(id), S_OK | S_FALSE) {
            icon.verified = true;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::path;

    #[test]
    fn normalizes_system_root_variants() {
        let root = std::env::var("SystemRoot").unwrap_or_else(|_| r"C:\Windows".into());
        let expected = format!(r"{}\System32\MusNotifyIcon.exe", root).to_lowercase();
        assert_eq!(path(r"%SystemRoot%\System32\MusNotifyIcon.exe"), expected);
        assert_eq!(path(r"\SystemRoot\System32\MusNotifyIcon.exe"), expected);
    }
}
