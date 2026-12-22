#pragma once
enum TrayMenuCommand : UINT {
    SettingsCommand = 1,
    ResourcesCommand,
    ReloadCommand = 4,
    RestoreCommand,
    ExitCommand,
    EditConfigCommand,
    OpenLogCommand,
    ToggleLogCommand,
    WallpaperCommand,
    ReapplyWallpaperCommand,
    CheckUpdateCommand
};
#ifdef NATIVE_TEST_BUILD
static void (*testOpenTrayText)(const std::wstring&) = nullptr;
#endif
static void OpenTrayText(const std::wstring& path) {
#ifdef NATIVE_TEST_BUILD
    if (testOpenTrayText) {
        testOpenTrayText(path);
        return;
    }
#endif
    if ((INT_PTR)ShellExecuteW(app.window, L"open", L"notepad.exe", (L"\"" + path + L"\"").c_str(), app.root.c_str(), SW_SHOWNORMAL) <= 32)
        app.LogError(L"无法打开文件：" + path);
}
static void ReapplyWallpaper() {
    std::wstring error;
    if (Wallpaper::Reapply(app.root, error)) {
        WallpaperPage::Refresh(app.sheet.pages[MonitorsPage]);
    } else {
        app.LogError(error);
        MessageBoxW(app.window, error.c_str(), L"重新应用壁纸", MB_ICONWARNING);
    }
}
static void ToggleLogging() {
    bool previous = DebugLog::enabled.load();
    DebugLog::Write(L"DEBUG logging disabled");
    DebugLog::enabled = !previous;
    if (!SaveSettings()) {
        DebugLog::enabled             = previous;
        app.rules.config.debugLogging = previous;
        MessageBoxW(app.window, L"无法保存日志开关", L"TrayGroups", MB_ICONERROR);
    } else {
        DebugLog::Write(L"DEBUG logging enabled");
    }
}
// 菜单和分派共用一份命令定义。编号保留旧实例、快捷入口和测试使用的值。
struct MenuAction {
    UINT           id;
    const wchar_t* title;
    void (*run)();
    bool capture = false;
};
static constexpr MenuAction TrayActions[] = {
    {SettingsCommand, L"设置分组…", [] { ShowSettings(); }},
    {ResourcesCommand, L"资源占用", ShowResources},
    {WallpaperCommand, L"显示器壁纸…", [] { ShowSettings(MonitorsPage); }},
    {ReapplyWallpaperCommand, L"重新应用壁纸", ReapplyWallpaper},
    {ReloadCommand, L"重新加载配置并刷新", [] { PostMessageW(app.window, RefreshApp, 0, 0); }},
    {EditConfigCommand, L"编辑 groups.ini 配置文件", [] { OpenTrayText(app.ini); }},
    {OpenLogCommand, L"打开本地调试日志", [] { OpenTrayText(DebugLog::path); }},
    {ToggleLogCommand, L"记录本地调试日志", ToggleLogging},
    {CheckUpdateCommand, L"检查更新…", CheckForUpdates},
    {RestoreCommand, L"恢复本程序隐藏的全部图标", RestoreAllOwnedIcons},
    {ExitCommand, L"退出（恢复原图标）", [] { PostMessageW(app.window, StopApp, 0, 0); }},
    {CaptureMenu::CaptureNowCommand, L"立即截图", CaptureTimer::QueueCapture, true},
    {CaptureMenu::PauseCommand, L"暂停定时截图", CaptureTimer::TogglePause, true},
    {CaptureMenu::SettingsCommand, L"设置保存目录和文件名…", [] { ShowSettings(CapturePage); }, true},
    {CaptureMenu::ResourcesCommand, L"截图资源占用", ShowResources, true},
    {CaptureMenu::FolderCommand, L"打开截图目录", CaptureTimer::OpenFolder, true},
};
static HMENU CreateRootMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return nullptr;
    NativeHandles::Unique<HMENU, DestroyMenu> sub(CreatePopupMenu());
    if (sub) {
        AppendMenuW(sub, MF_STRING | MF_DISABLED, 0, CaptureTimer::MenuStatus().c_str());
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    }
    for (const auto& item : TrayActions) {
        if (item.id == CheckUpdateCommand)
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (auto target = item.capture ? (HMENU)sub : menu)
            AppendMenuW(target, MF_STRING, item.id, item.title);
    }
    if (sub) {
        CheckMenuItem(sub, CaptureMenu::PauseCommand, CaptureTimer::IsPaused() ? MF_CHECKED : MF_UNCHECKED);
        if (InsertMenuW(menu, WallpaperCommand, MF_BYCOMMAND | MF_POPUP, (UINT_PTR)(HMENU)sub, L"定时截图"))
            sub.Release();
    }
    CheckMenuItem(menu, ToggleLogCommand, DebugLog::enabled ? MF_CHECKED : MF_UNCHECKED);
    return menu;
}
static bool HandleTrayCommand(UINT command) {
    DebugLog::Write(L"MENU command=" + std::to_wstring(command));
    if (command == IDC_RESTORE_ALL)
        command = RestoreCommand;
    for (const auto& action : TrayActions)
        if (action.id == command) {
            action.run();
            return true;
        }
    return false;
}
static void RootMenu() {
    DebugLog::Write(L"MENU open");
    app.panel.Close();
    HMENU menu = CreateRootMenu();
    if (!menu)
        return;
    auto point = PanelAnchor();
    SetForegroundWindow(app.window);
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, app.window, nullptr);
    DestroyMenu(menu);
    PostMessageW(app.window, WM_NULL, 0, 0);
    if (command)
        PostMessageW(app.window, WM_COMMAND, command, 0);
}
