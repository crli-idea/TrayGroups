#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "../ui/WallpaperPage.h"
#include "../update/UpdateHost.h"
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
static void ReapplyWallpaper(Application& app) {
    std::wstring error;
    if (Wallpaper::Reapply(app.tray.root, error)) {
        WallpaperPage::Refresh(app.sheet.pages[MonitorsPage]);
    } else {
        app.tray.LogError(error);
        MessageBoxW(app.window, error.c_str(), L"重新应用壁纸", MB_ICONWARNING);
    }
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
static void CheckForUpdates(Application& app) {
    HWND owner = app.sheet.window ? app.sheet.window : app.window;
    if (Update::Running()) {
        MessageBoxW(owner, L"更新窗口已打开，请完成当前检查。", L"TrayGroups", MB_ICONINFORMATION);
    } else if (app.tray.phase == TraySession::Phase::Running && !Update::Start(app.tray.root)) {
        MessageBoxW(owner, L"无法启动更新器，请检查程序目录的写入权限。", L"TrayGroups", MB_ICONWARNING);
    }
}
// 设置页和面板的同名按钮直接复用菜单命令。
struct MenuAction {
    UINT           id;
    const wchar_t* title;
    void (*run)(Application&);
    bool capture = false;
};
static void ShowResources(Application& app) {
    app.resources.Show(app.tray, app.icon);
}
static constexpr MenuAction TrayActions[] = {
    {SettingsCommand, L"设置分组…", [](Application& app) { app.ShowSettings(); }},
    {IDC_RESOURCES, L"资源占用", ShowResources},
    {WallpaperCommand, L"显示器壁纸…", [](Application& app) { app.ShowSettings(MonitorsPage); }},
    {ReapplyWallpaperCommand, L"重新应用壁纸", ReapplyWallpaper},
    {ReloadCommand, L"重新加载配置并刷新", [](Application& app) { PostMessageW(app.window, RefreshApp, 0, 0); }},
    {EditConfigCommand, L"编辑 groups.ini 配置文件", [](Application& app) { OpenTrayText(app, app.tray.ini); }},
    {OpenLogCommand, L"打开本地调试日志", [](Application& app) { OpenTrayText(app, DebugLog::path); }},
    {ToggleLogCommand, L"记录本地调试日志", ToggleLogging},
    {IDC_CHECK_UPDATE, L"检查更新…", CheckForUpdates},
    {IDC_RESTORE_ALL, L"恢复本程序隐藏的全部图标", [](Application& app) { app.RestoreAllOwnedIcons(); }},
    {ExitCommand, L"退出（恢复原图标）", [](Application& app) { PostMessageW(app.window, StopApp, 0, 0); }},
    {IDC_CAPTURE_NOW, L"立即截图", [](Application&) { CaptureTimer::QueueCapture(); }, true},
    {PauseCommand, L"暂停定时截图", [](Application&) { CaptureTimer::TogglePause(); }, true},
    {IDC_CAPTURE_SETTINGS, L"设置保存目录和文件名…", [](Application& app) { app.ShowSettings(CapturePage); }, true},
    {CaptureResourcesCommand, L"截图资源占用", ShowResources, true},
    {IDC_CAPTURE_FOLDER, L"打开截图目录", [](Application&) { CaptureTimer::OpenFolder(); }, true},
};
HMENU CreateRootMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return nullptr;
    NativeHandles::Unique<HMENU, DestroyMenu> sub(CreatePopupMenu());
    if (sub) {
        AppendMenuW(sub, MF_STRING | MF_DISABLED, 0, CaptureTimer::MenuStatus().c_str());
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    }
    for (const auto& item : TrayActions) {
        if (item.id == IDC_CHECK_UPDATE)
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (auto target = item.capture ? (HMENU)sub : menu)
            AppendMenuW(target, MF_STRING, item.id, item.title);
    }
    if (sub) {
        CheckMenuItem(sub, PauseCommand, CaptureTimer::IsPaused() ? MF_CHECKED : MF_UNCHECKED);
        if (InsertMenuW(menu, WallpaperCommand, MF_BYCOMMAND | MF_POPUP, (UINT_PTR)(HMENU)sub, L"定时截图"))
            sub.Release();
    }
    CheckMenuItem(menu, ToggleLogCommand, DebugLog::enabled ? MF_CHECKED : MF_UNCHECKED);
    return menu;
}
void Application::HandleTrayCommand(UINT command) {
    DebugLog::Write(L"MENU command=" + std::to_wstring(command));
    if (command == PauseWatchCommand && tray.phase == TraySession::Phase::Running) {
        if (watch.Active())
            watch.Stop();
        else
            watch.Configure(TraySupport::ReadText(tray.ini));
        return;
    }
    if (auto action = std::ranges::find(TrayActions, command, &MenuAction::id); action != std::end(TrayActions))
        action->run(*this);
}
void Application::RootMenu() {
    DebugLog::Write(L"MENU open");
    panel.Close();
    HMENU menu = CreateRootMenu();
    if (!menu)
        return;
    if (watch.Configured())
        InsertMenuW(menu, ToggleLogCommand, MF_BYCOMMAND | MF_STRING, PauseWatchCommand,
                    watch.Active() ? L"暂停 Q-Dir 卡死恢复" : L"继续 Q-Dir 卡死恢复");
    auto point = PanelAnchor();
    SetForegroundWindow(window);
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, window, nullptr);
    DestroyMenu(menu);
    PostMessageW(window, WM_NULL, 0, 0);
    if (command)
        PostMessageW(window, WM_COMMAND, command, 0);
}
