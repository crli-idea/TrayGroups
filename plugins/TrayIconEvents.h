#pragma once
#include <windows.h>
#include <shellapi.h>
namespace AppEvents {
inline constexpr UINT TrayIconId = 1;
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

} // namespace AppEvents
