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
    Config::Transaction change(app.tray.profilePath);
    change.root[L"host"].FlagTo(L"debug_logging", !previous);
    if (!change.Save()) {
        MessageBoxW(app.window, L"无法保存日志开关", L"TrayGroups", MB_ICONERROR);
    } else {
        app.tray.rules.config.debugLogging = DebugLog::enabled = !previous;
        DebugLog::Write(L"DEBUG logging enabled");
    }
}
namespace {
struct HostAction {
    UINT           command;
    const wchar_t* title;
    void (*run)(Application&);
};
constexpr HostAction actions[]{
    {ReloadCommand, L"重新加载配置并刷新", [](Application& app) { PostMessageW(app.window, RefreshApp, 0, 0); }},
    {EditConfigCommand, L"编辑 groups.yml 配置文件", [](Application& app) { OpenTrayText(app, app.tray.profilePath); }},
    {OpenLogCommand, L"打开本地调试日志", [](Application& app) { OpenTrayText(app, DebugLog::path); }},
    {ToggleLogCommand, L"记录本地调试日志", ToggleLogging},
    {ExitCommand, L"退出（恢复原图标）", [](Application& app) { PostMessageW(app.window, StopApp, 0, 0); }},
};
} // namespace
HMENU CreateRootMenu(const Application& app) {
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return nullptr;
    AppendMenuW(menu, MF_STRING, SettingsCommand, L"设置…");
    app.plugins.AppendToMenu(menu);
    for (auto& action : actions) {
        if (action.command == ExitCommand)
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, action.command, action.title);
    }
    if (DebugLog::enabled)
        CheckMenuItem(menu, ToggleLogCommand, MF_BYCOMMAND | MF_CHECKED);
    return menu;
}

void Application::HandleTrayCommand(UINT command) {
    if (!Running())
        return;
    DebugLog::Write(L"MENU command=" + std::to_wstring(command));
    if (command == IDC_FEATURE_MENU)
        return RootMenu();
    if (command == OpenPanelCommand)
        return ShowGroups();
    if (command == SettingsCommand)
        return ShowSettings();
    for (auto& action : actions)
        if (action.command == command)
            return action.run(*this);
    plugins.Command(*this, command);
}
void Application::RootMenu() {
    DebugLog::Write(L"MENU open");
    panel.Close();
    plugins.Scan(tray.root);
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
