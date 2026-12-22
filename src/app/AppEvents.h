#pragma once
#include <windows.h>

#include "../capture/CaptureTimer.h"
#include <shellapi.h>

// 保持宿主消息编号稳定。旧实例收到升级程序或命令行发来的消息时仍能正常退出。
inline constexpr UINT     TrayCallback = WM_APP + 1, StopApp = WM_APP + 3, RefreshApp = WM_APP + 4, RestoreAllApp = WM_APP + 5,
                          TrayActionMessage = WM_APP + 8;
inline constexpr UINT     TrayIconId        = 1;
inline constexpr UINT_PTR ResourceTimer = 2, RefreshTimer = 3, SingleTimer = 4, ReFoldTimer = 5, RestoreTimer = 6;

namespace CaptureMenu {
inline constexpr UINT CaptureNowCommand = 2101, PauseCommand = 2102, SettingsCommand = 2103, ResourcesCommand = 2104, FolderCommand = 2105;
}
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
// 退出期间只允许恢复重试。打开设置或面板时暂停常规刷新，截图定时器继续工作。
struct Timers {
    void (*capture)();
    void (*restore)();
    void (*refold)();
    void (*refresh)();
    void Dispatch(UINT_PTR id, bool running, bool editing) const {
        if (id == RestoreTimer)
            return restore();
        if (!running)
            return;
        if (id == CaptureTimer::IntegratedTimer)
            capture();
        else if (id == ReFoldTimer)
            refold();
        else if (id == RefreshTimer && !editing)
            refresh();
    }
};
} // namespace AppEvents
