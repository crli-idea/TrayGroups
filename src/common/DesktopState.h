#pragma once
#include "tg/win32/NativeHandles.h"
#include <wtsapi32.h>

// 锁屏后启动时可能收不到锁屏通知，输入桌面也可能仍叫 Default。
namespace DesktopState {
struct Session {
    bool locked, active;
};
inline Session Current() {
    LPWSTR data  = nullptr;
    DWORD  bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx, &data, &bytes))
        return {};
    auto    info = reinterpret_cast<const WTSINFOEXW*>(data);
    Session state{};
    if (bytes >= sizeof(*info) && info->Level == 1) {
        const auto& s = info->Data.WTSInfoExLevel1;
        state         = {s.SessionFlags == WTS_SESSIONSTATE_LOCK, s.SessionState == WTSActive && s.SessionFlags == WTS_SESSIONSTATE_UNLOCK};
    }
    WTSFreeMemory(data);
    return state;
}
inline bool DefaultInput() {
    NativeHandles::Unique<HDESK, CloseDesktop> desktop(OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS));
    wchar_t                                    name[128]{};
    DWORD                                      bytes = 0;
    return desktop && GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), &bytes) && !_wcsicmp(name, L"Default");
}
} // namespace DesktopState
