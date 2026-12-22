#pragma once
#include <windows.h>

#include "../capture/CaptureTimer.h"
#include <shellapi.h>

// 保持宿主消息编号稳定。旧实例收到升级程序或命令行发来的消息时仍能正常退出。
inline constexpr UINT     TrayCallback = WM_APP + 1, StopApp = WM_APP + 3, RefreshApp = WM_APP + 4, RestoreAllApp = WM_APP + 5,
                          TrayActionMessage = WM_APP + 8;
inline constexpr UINT     TrayIconId        = 1;
inline constexpr UINT_PTR ResourceTimer = 2, RefreshTimer = 3, ReFoldTimer = 5, RestoreTimer = 6;

namespace AppEvents {
enum class Action : WPARAM { Ignore, TogglePanel, OpenMenu };
// T 固定注册为 v4，鼠标松开由系统紧接着的激活通知处理。
inline Action Decode(LPARAM message) {
    if (HIWORD(message) != TrayIconId)
        return Action::Ignore;
    auto event = LOWORD(message);
    if (event == WM_CONTEXTMENU)
        return Action::OpenMenu;
    return event == NIN_SELECT || event == NIN_KEYSELECT ? Action::TogglePanel : Action::Ignore;
}
// 退出期间只允许恢复重试。打开设置或面板时暂停常规刷新，截图定时器继续工作。
inline UINT_PTR Timer(UINT_PTR id, bool running, bool editing) {
    if (id == RestoreTimer)
        return id;
    if (!running || (editing && id == RefreshTimer))
        return 0;
    return id == CaptureTimer::IntegratedTimer || id == ReFoldTimer || id == RefreshTimer ? id : 0;
}
} // namespace AppEvents
