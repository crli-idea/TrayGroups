use crate::session::{Access, Result, Row, Session};
use std::ptr::null_mut;
use windows_sys::Win32::{
    Foundation::*,
    Graphics::Gdi::*,
    UI::{Controls::*, HiDpi::*, WindowsAndMessaging::*},
};

pub const BUTTON: u32 = WM_APP + 31;
pub const SAVE: usize = 11;
pub const CLEAR: usize = 12;
pub const REFRESH: usize = 13;
pub const PAUSE: usize = 14;
pub const SHOW: usize = 15;

use crate::ui::Dialog;
use native_dialog::wide;
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{EnableWindow, SetFocus};

unsafe fn selected(list: HWND) -> isize {
    SendMessageW(list, LVM_GETNEXTITEM, usize::MAX, LVNI_SELECTED as isize)
}

// A mouse click can run a nested ListView message loop. Update from the actual
// selected row synchronously, without borrowing the App or posting a second event.
unsafe fn select(h: HWND) {
    let list = GetDlgItem(h, 1);
    let mut item = LVITEMW {
        mask: LVIF_PARAM,
        iItem: selected(list) as i32,
        ..Default::default()
    };
    let have = item.iItem >= 0 && SendMessageW(list, LVM_GETITEMW, 0, &mut item as *mut _ as isize) != 0;
    let reason = match (have, item.lParam) {
        (false, _) => "请选择一个托盘图标。",
        (_, 1) => "此图标由原程序隐藏，无法接管。",
        (_, 2) => "暂时无法确认图标来源，请刷新后重试。",
        (_, 3) => "同一程序有多个无法区分的图标，不能单独分组。",
        _ => "选择已有分组，或输入新组名后保存。",
    };
    let ungrouped = item.lParam == 4;
    let mut field = |col| {
        let mut buf = [0u16; 256];
        item.iSubItem = col;
        item.pszText = buf.as_mut_ptr();
        item.cchTextMax = buf.len() as i32;
        let n = SendMessageW(
            list,
            LVM_GETITEMTEXTW,
            item.iItem as usize,
            &mut item as *mut _ as isize,
        );
        String::from_utf16_lossy(&buf[..n as usize])
    };
    let name = if have {
        format!("已选：{}  ·  {}", field(0), field(1))
    } else {
        "托盘图标".into()
    };
    let group = if have && !ungrouped { field(2) } else { String::new() };
    let enabled = have && matches!(item.lParam, 0 | 4);
    SetDlgItemTextW(h, 3, wide(&name).as_ptr());
    SetDlgItemTextW(h, 16, wide(reason).as_ptr());
    let edit = GetDlgItem(h, 10);
    SetWindowTextW(edit, wide(&group).as_ptr());
    EnableWindow(edit, enabled as i32);
    EnableWindow(GetDlgItem(h, 11), enabled as i32);
    EnableWindow(GetDlgItem(h, 12), (enabled && !group.is_empty()) as i32);
}

// DWLP_USER belongs to the editor; the layout owns GWLP_USERDATA.
const EDITING: i32 = (std::mem::size_of::<LRESULT>() + std::mem::size_of::<DLGPROC>()) as i32;
unsafe extern "system" fn proc(h: HWND, m: u32, w: WPARAM, l: LPARAM) -> isize {
    match m {
        WM_DPICHANGED | WM_SIZE => {
            let result = crate::ui::standard(h, m, w, l);
            columns(GetDlgItem(h, 1));
            return result;
        }
        WM_NOTIFY if w == 1 && l != 0 && (*(l as *const NMHDR)).code == LVN_ITEMCHANGED => {
            let n = &*(l as *const NMLISTVIEW);
            if (n.uNewState ^ n.uOldState) & LVIS_SELECTED != 0 && GetWindowLongPtrW(h, EDITING) == 0 {
                select(h);
            }
        }
        WM_NOTIFY if w == 1 && l != 0 && (*(l as *const NMHDR)).code == NM_DBLCLK => {
            let edit = GetDlgItem(h, 10);
            if (*(l as *const NMITEMACTIVATE)).iItem >= 0
                && windows_sys::Win32::UI::Input::KeyboardAndMouse::IsWindowEnabled(edit) != 0
            {
                SetFocus(edit);
                SendMessageW(edit, CB_SETEDITSEL, 0, 0xffff0000u32 as isize);
            }
        }
        WM_COMMAND if (w == IDOK as usize && l == 0) || (SAVE..=SHOW).contains(&w) => {
            PostMessageW(h, BUTTON, if w == IDOK as usize { SAVE } else { w }, 0);
        }
        _ => return crate::ui::standard(h, m, w, l),
    }
    1
}

unsafe fn columns(list: HWND) {
    let mut rect = RECT::default();
    if GetClientRect(list, &mut rect) == 0 {
        return;
    }
    for (i, percent) in [29, 38, 17, 16].into_iter().enumerate() {
        SendMessageW(list, LVM_SETCOLUMNWIDTH, i, (rect.right * percent / 100) as isize);
    }
}

pub struct Editor {
    pub dialog: Dialog,
    list: HWND,
    edit: HWND,
    rows: Vec<Row>,
}
impl Editor {
    pub unsafe fn new() -> Result<Self> {
        let dialog = Dialog::new(101, Some(proc))?;
        let hwnd = dialog.hwnd;
        let list = GetDlgItem(hwnd, 1);
        let edit = GetDlgItem(hwnd, 10);
        SetWindowTheme(list, windows_sys::core::w!("Explorer"), std::ptr::null());
        SendMessageW(edit, CB_LIMITTEXT, 48, 0);
        SendMessageW(
            list,
            LVM_SETEXTENDEDLISTVIEWSTYLE,
            0,
            (LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP) as isize,
        );
        for (index, label) in ["应用", "图标提示", "分组", "状态"].into_iter().enumerate() {
            let mut text = wide(label);
            let column = LVCOLUMNW {
                mask: LVCF_TEXT,
                pszText: text.as_mut_ptr(),
                ..Default::default()
            };
            SendMessageW(list, LVM_INSERTCOLUMNW, index, &column as *const _ as isize);
        }
        Ok(Self {
            dialog,
            list,
            edit,
            rows: vec![],
        })
    }

    fn selection(&self) -> Option<&Row> {
        self.rows.get(unsafe { selected(self.list) } as usize)
    }
    pub fn fill(&mut self, state: &mut Session) -> Result<()> {
        let rows = state.editor_rows()?;
        self.populate(state, rows);
        Ok(())
    }
    fn populate(&mut self, state: &Session, mut rows: Vec<Row>) {
        unsafe {
            let previous = self.selection().map(|r| &r.icon.identity);
            let mut current = rows.iter().position(|r| Some(&r.icon.identity) == previous);
            SetWindowLongPtrW(self.dialog.hwnd, EDITING, 1);
            SendMessageW(self.list, WM_SETREDRAW, 0, 0);
            SendMessageW(self.list, LVM_DELETEALLITEMS, 0, 0);
            let size = (20 * GetDpiForWindow(self.dialog.hwnd) as i32 / 96).max(16);
            let images = ImageList_Create(size, size, ILC_COLOR32 | ILC_MASK, 24, 8);
            let old = SendMessageW(self.list, LVM_SETIMAGELIST, LVSIL_SMALL as usize, images as isize);
            if old != 0 {
                ImageList_Destroy(old as _);
            }
            SendMessageW(self.edit, CB_RESETCONTENT, 0, 0);
            for name in state.group_names() {
                SendMessageW(self.edit, CB_ADDSTRING, 0, wide(name).as_ptr() as isize);
            }
            for (i, r) in rows.iter_mut().enumerate() {
                let reason = match state.access(r) {
                    Access::Editable => 0,
                    Access::HiddenByOwner => 1,
                    Access::Unverified => 2,
                    Access::Ambiguous => 3,
                };
                let ic = &mut r.icon;
                ic.prepare(size.max(8), false);
                let image = if ic.image.0.is_null() {
                    -1
                } else {
                    ImageList_ReplaceIcon(images, -1, ic.image.0)
                };
                // The list now owns its copy of the pixels.
                ic.image = crate::shell::Image(null_mut());
                let program = ic.program();
                let stem = program.strip_suffix(".exe").unwrap_or(program);
                let hint = ic
                    .hint()
                    .lines()
                    .map(str::trim)
                    .filter(|s| !s.is_empty())
                    .collect::<Vec<_>>()
                    .join(" · ");
                if reason == 0 {
                    current.get_or_insert(i);
                }
                let status = match reason {
                    1 => "原本隐藏",
                    2 => "未核验",
                    3 => "无法区分",
                    _ if state.owned.contains(&ic.identity) => "已折叠",
                    _ if r.rule.conflict => "规则冲突",
                    _ if r.rule.group.is_some() && state.paused => "暂停中",
                    _ => "可见",
                };
                let fields = [stem, &hint, r.rule.group.as_deref().unwrap_or("未分组"), status];
                for (col, value) in fields.iter().enumerate() {
                    let mut text = wide(value);
                    let item = LVITEMW {
                        mask: LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM,
                        lParam: if reason == 0 && r.rule.group.is_none() {
                            4
                        } else {
                            reason
                        },
                        iItem: i as i32,
                        iSubItem: col as i32,
                        pszText: text.as_mut_ptr(),
                        iImage: image,
                        ..Default::default()
                    };
                    let msg = if col == 0 { LVM_INSERTITEMW } else { LVM_SETITEMTEXTW };
                    SendMessageW(self.list, msg, i, &item as *const _ as isize);
                }
            }
            self.rows = rows;
            SetDlgItemTextW(
                self.dialog.hwnd,
                PAUSE as i32,
                wide(if state.paused {
                    "启用折叠"
                } else {
                    "恢复全部并暂停"
                })
                .as_ptr(),
            );
            SetWindowLongPtrW(self.dialog.hwnd, EDITING, 0);
            if let Some(index) = current {
                let item = LVITEMW {
                    state: LVIS_SELECTED | LVIS_FOCUSED,
                    stateMask: LVIS_SELECTED | LVIS_FOCUSED,
                    ..Default::default()
                };
                SendMessageW(self.list, LVM_SETITEMSTATE, index, &item as *const _ as isize);
                SendMessageW(self.list, LVM_ENSUREVISIBLE, index, 0);
            }
            SendMessageW(self.list, WM_SETREDRAW, 1, 0);
            columns(self.list);
            InvalidateRect(self.list, std::ptr::null(), 1);
            select(self.dialog.hwnd);
        }
    }

    pub fn save(&mut self, state: &mut Session, clear: bool) -> Result<()> {
        let row = self.selection().ok_or("no_selection")?;
        state.assign(row, (!clear).then(|| self.dialog.text(10)))?;
        self.fill(state)?;
        self.dialog.set(16, if clear { "已取消分组" } else { "已保存分组" });
        Ok(())
    }
}

#[cfg(test)]
#[path = "../test/editor.rs"]
mod tests;
