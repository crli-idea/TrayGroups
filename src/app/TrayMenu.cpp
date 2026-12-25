#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "Application.h"

static void OpenTrayText(Application& app, const std::wstring& path) {
#ifdef NATIVE_TEST_BUILD
    if (testOpenTrayText) {
        testOpenTrayText(path);
        return;
    }
#endif
    if ((INT_PTR)ShellExecuteW(app.window, L"open", L"notepad.exe", (L"\"" + path + L"\"").c_str(), app.tray.root.c_str(), SW_SHOWNORMAL) <= 32)
        app.tray.LogError(L"无法打开文件：" + path);
}
static void ToggleLogging(Application& app) {
    bool previous = DebugLog::enabled.load();
    DebugLog::Write(L"DEBUG logging disabled");
    DebugLog::enabled = !previous;
    if (!app.SaveSettings()) {
        DebugLog::enabled                  = previous;
        app.tray.rules.config.debugLogging = previous;
        MessageBoxW(app.window, L"无法保存日志开关", L"TrayGroups", MB_ICONERROR);
    } else {
        DebugLog::Write(L"DEBUG logging enabled");
    }
}
HMENU CreateRootMenu(const Application& app) {
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return nullptr;
    AppendMenuW(menu, MF_STRING, SettingsCommand, L"设置…");
    app.plugins.AppendCommands(app, menu);
    if (!app.plugins.extensions.TrayActive() && app.plugins.Has(PluginId::Groups))
        AppendMenuW(menu, MF_STRING, OpenPanelCommand, L"打开分组面板");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    app.plugins.AppendSwitches(menu);
    AppendMenuW(menu, MF_STRING, ReloadCommand, L"重新加载配置并刷新");
    AppendMenuW(menu, MF_STRING, EditConfigCommand, L"编辑 groups.ini 配置文件");
    AppendMenuW(menu, MF_STRING, OpenLogCommand, L"打开本地调试日志");
    AppendMenuW(menu, MF_STRING | (DebugLog::enabled ? MF_CHECKED : 0), ToggleLogCommand, L"记录本地调试日志");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ExitCommand, L"退出（恢复原图标）");
    return menu;
}

void Application::HandleTrayCommand(UINT command) {
    if (tray.phase != TraySession::Phase::Running)
        return;
    DebugLog::Write(L"MENU command=" + std::to_wstring(command));
    switch (command) {
    case IDC_FEATURE_MENU:
        RootMenu();
        break;
    case OpenPanelCommand:
        ShowGroups();
        break;
    case SettingsCommand:
        ShowSettings();
        break;
    case ReloadCommand:
        PostMessageW(window, RefreshApp, 0, 0);
        break;
    case EditConfigCommand:
        OpenTrayText(*this, tray.ini);
        break;
    case OpenLogCommand:
        OpenTrayText(*this, DebugLog::path);
        break;
    case ToggleLogCommand:
        ToggleLogging(*this);
        break;
    case ExitCommand:
        PostMessageW(window, StopApp, 0, 0);
        break;
    default:
        plugins.Command(*this, command);
    }
}
void Application::RootMenu() {
    DebugLog::Write(L"MENU open");
    panel.Close();
    plugins.extensions.Scan(tray.root);
    HMENU menu = CreateRootMenu(*this);
    if (!menu)
        return;
    auto point = PanelAnchor();
    SetForegroundWindow(window);
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, window, nullptr);
    DestroyMenu(menu);
    PostMessageW(window, WM_NULL, 0, 0);
    if (command)
        PostMessageW(window, WM_COMMAND, command, 0);
}
