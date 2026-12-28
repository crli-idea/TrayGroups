use group_kit::{ops, ui::windows::*, Group, Value};
use windows_sys::Win32::{
    Foundation::*,
    UI::{Controls::*, WindowsAndMessaging::*},
};
pub fn focus(title: &str) -> bool {
    unsafe {
        let h = FindWindowW(wide("PlugHelm.View").as_ptr(), wide(title).as_ptr());
        if h.is_null() {
            return false;
        }
        ShowWindow(h, SW_RESTORE);
        SetForegroundWindow(h);
        true
    }
}
pub struct Tree {
    pub keys: Vec<String>,
    pub items: Vec<isize>,
}
impl Tree {
    pub fn build(w: &Window, g: &Group, rows: &[Value], select: &str) -> Self {
        let h = w.get(1);
        let mut tree = Self {
            keys: vec![],
            items: vec![],
        };
        unsafe {
            SendMessageW(h, TVM_DELETEITEM, 0, TVI_ROOT);
        }
        tree.add(h, 0, g, "", rows);
        if let Some(item) = tree
            .items
            .get(tree.keys.iter().position(|id| id == select).unwrap_or(0))
        {
            unsafe {
                SendMessageW(h, TVM_SELECTITEM, TVGN_CARET as usize, *item);
            }
        }
        tree
    }
    fn add(&mut self, h: HWND, parent: isize, g: &Group, prefix: &str, rows: &[Value]) {
        for group in &g.groups {
            let path = format!("{prefix}/{}", group.id);
            let ids = group.members();
            let ready = ids
                .iter()
                .filter(|p| ops::lookup(rows, p).is_some_and(|v| v["state"] == "ready"))
                .count();
            let item = tree_insert(
                h,
                parent,
                &format!("{}   {ready}/{}", group.name, ids.len()),
                self.keys.len(),
            );
            self.items.push(item);
            self.keys.push(path.clone());
            self.add(h, item, group, &path, rows);
        }
        for id in &g.plugins {
            self.items
                .push(tree_insert(h, parent, &ops::title(rows, id), self.keys.len()));
            self.keys.push(id.clone());
        }
    }
}
pub fn memory(pid: u64) -> String {
    use windows_sys::Win32::System::{ProcessStatus::*, Threading::*};
    unsafe {
        let h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, 0, pid as u32);
        if h.is_null() {
            return "不可读".into();
        }
        let mut v = PROCESS_MEMORY_COUNTERS_EX::default();
        let size = std::mem::size_of_val(&v) as u32;
        let ok = K32GetProcessMemoryInfo(h, (&mut v as *mut PROCESS_MEMORY_COUNTERS_EX).cast(), size);
        CloseHandle(h);
        if ok == 0 {
            "不可读".into()
        } else {
            format!("工作集 {:.2} MiB", v.WorkingSetSize as f64 / 1048576.)
        }
    }
}

use windows_sys::Win32::UI::{
    Input::KeyboardAndMouse::{GetCapture, ReleaseCapture, SetCapture, SetFocus},
    Shell::{DefSubclassProc, SetWindowSubclass},
};
pub fn drag_enabled(tree: HWND) {
    unsafe {
        SetWindowSubclass(tree, Some(mouse), 1, 0);
    }
}
unsafe extern "system" fn mouse(h: HWND, m: u32, w: usize, l: isize, _: usize, _: usize) -> isize {
    if matches!(m, WM_LBUTTONDOWN | WM_MOUSEMOVE | WM_LBUTTONUP) {
        let mut info = TVHITTESTINFO {
            pt: POINT {
                x: l as i16 as i32,
                y: (l >> 16) as i16 as i32,
            },
            ..Default::default()
        };
        let item = SendMessageW(h, TVM_HITTEST, 0, &mut info as *mut _ as isize);
        if m == WM_LBUTTONDOWN && info.flags & TVHT_ONITEM != 0 {
            SetFocus(h);
            SendMessageW(h, TVM_SELECTITEM, TVGN_CARET as usize, item);
            SetCapture(h);
            return 0;
        }
        if GetCapture() == h {
            if m == WM_MOUSEMOVE {
                SendMessageW(h, TVM_SELECTITEM, TVGN_DROPHILITE as usize, item);
                return 0;
            }
            if m == WM_LBUTTONUP {
                ReleaseCapture();
                SendMessageW(h, TVM_SELECTITEM, TVGN_DROPHILITE as usize, 0);
                if item != 0 && item != SendMessageW(h, TVM_GETNEXTITEM, TVGN_CARET as usize, 0) {
                    let mut data = TVITEMW {
                        mask: TVIF_PARAM,
                        hItem: item,
                        ..Default::default()
                    };
                    if SendMessageW(h, TVM_GETITEMW, 0, &mut data as *mut _ as isize) != 0 {
                        PostMessageW(GetParent(h), WM_COMMAND, 39 | ((data.lParam as usize) << 16), 0);
                    }
                }
                return 0;
            }
        }
    }
    DefSubclassProc(h, m, w, l)
}
pub fn locate(g: &Group, id: &str, path: String) -> Option<(String, usize)> {
    if let Some(i) = g.plugins.iter().position(|p| p == id) {
        return Some((path, i));
    }
    g.groups
        .iter()
        .find_map(|sub| locate(sub, id, format!("{path}/{}", sub.id)))
}
