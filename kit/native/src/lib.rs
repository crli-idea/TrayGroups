// Enable themed common controls for this App's UI thread, not the whole Runtime.
use std::ptr::null_mut;
use windows_sys::Win32::Foundation::*;
use windows_sys::Win32::UI::WindowsAndMessaging::*;
type Result<T> = std::result::Result<T, &'static str>;
use windows_sys::Win32::System::{
    ApplicationInstallationAndServicing::*, LibraryLoader::*, WindowsProgramming::*,
};

pub struct Styles(usize, HANDLE);
/// # Safety
/// Must run inside the owning DLL.
pub unsafe fn module() -> HINSTANCE {
    let mut dll = null_mut();
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        module as *const u16,
        &mut dll,
    );
    dll
}
impl Styles {
    /// # Safety
    /// Drop on the activating thread after destroying its windows.
    pub unsafe fn activate() -> Result<Self> {
        let spec = ACTCTXW {
            cbSize: std::mem::size_of::<ACTCTXW>() as u32,
            dwFlags: ACTCTX_FLAG_HMODULE_VALID | ACTCTX_FLAG_RESOURCE_NAME_VALID,
            hModule: module(),
            lpResourceName: 2usize as _,
            ..Default::default()
        };

        let context = CreateActCtxW(&spec);
        if context == INVALID_HANDLE_VALUE {
            #[cfg(test)]
            eprintln!("styles error {}", GetLastError());
            return Err("styles");
        }
        let mut cookie = 0;
        let ok = ActivateActCtx(context, &mut cookie);

        if ok == 0 {
            ReleaseActCtx(context);
            return Err("styles");
        }
        Ok(Self(cookie, context))
    }
}
impl Drop for Styles {
    fn drop(&mut self) {
        unsafe {
            DeactivateActCtx(0, self.0);
            ReleaseActCtx(self.1);
        }
    }
}

pub fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain([0]).collect()
}

/// Wait for one event at a time so the host queue and background timer stay responsive.
pub fn next_message(wait: std::time::Duration) -> Result<Option<MSG>> {
    let mut msg = MSG::default();
    unsafe {
        if PeekMessageW(&mut msg, null_mut(), 0, 0, PM_REMOVE) != 0 {
            return Ok(Some(msg));
        }
        if MsgWaitForMultipleObjectsEx(
            0,
            std::ptr::null(),
            wait.as_millis().min(u32::MAX as u128) as u32,
            QS_ALLINPUT,
            MWMO_INPUTAVAILABLE,
        ) == WAIT_FAILED
        {
            return Err("message_wait");
        }
    }
    Ok(None)
}
