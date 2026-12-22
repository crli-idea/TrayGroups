#pragma once
#include <windows.h>

#include "../capture/CaptureTimer.h"
#include <shellapi.h>

// 保持宿主消息编号稳定。旧实例收到升级程序或命令行发来的消息时仍能正常退出。
inline constexpr UINT     TrayCallback = WM_APP + 1, StopApp = WM_APP + 3, RefreshApp = WM_APP + 4, RestoreAllApp = WM_APP + 5,
                          TrayActionMessage = WM_APP + 8;
inline constexpr UINT     TrayIconId        = 1;
inline constexpr UINT_PTR ResourceTimer = 2, RefreshTimer = 3, SingleTimer = 4, ReFoldTimer = 5, RestoreTimer = 6;

namespace AppEvents {
enum class Action : WPARAM { Ignore, TogglePanel, OpenMenu };
struct Click {
    UINT   id, event;
    Action action;
};
// 只解码一次。v4 右键会先收到松键，再收到菜单通知，不能打开两次。
inline Click Decode(WPARAM w, LPARAM l) {
    bool   legacy = HIWORD(l) == 0;
    UINT   id = legacy ? (UINT)w : HIWORD(l), event = LOWORD(l);
    Action action = Action::Ignore;
    if (id == TrayIconId) {
        if (event == WM_CONTEXTMENU || (legacy && event == WM_RBUTTONUP))
            action = Action::OpenMenu;
        else if (event == NIN_SELECT || event == NIN_KEYSELECT || (legacy && event == WM_LBUTTONUP))
            action = Action::TogglePanel;
    }
    return {id, event, action};
}
enum class Timer { Ignore, Capture, Restore, Refold, Refresh };
inline Timer RouteTimer(UINT_PTR id, bool running, bool editing) {
    if (id == RestoreTimer)
        return Timer::Restore;
    if (!running)
        return Timer::Ignore;
    if (id == CaptureTimer::IntegratedTimer)
        return Timer::Capture;
    if (id == ReFoldTimer)
        return Timer::Refold;
    return id == RefreshTimer && !editing ? Timer::Refresh : Timer::Ignore;
}
} // namespace AppEvents
