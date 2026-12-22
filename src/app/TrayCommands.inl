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
static HMENU CreateRootMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return nullptr;
    AppendMenuW(menu, MF_STRING, SettingsCommand, L"设置分组…");
    AppendMenuW(menu, MF_STRING, ResourcesCommand, L"资源占用");
    CaptureTimer::AddMenu(menu);
    AppendMenuW(menu, MF_STRING, WallpaperCommand, L"显示器壁纸…");
    AppendMenuW(menu, MF_STRING, ReapplyWallpaperCommand, L"重新应用壁纸");
    AppendMenuW(menu, MF_STRING, ReloadCommand, L"重新加载配置并刷新");
    AppendMenuW(menu, MF_STRING, EditConfigCommand, L"编辑 groups.ini 配置文件");
    AppendMenuW(menu, MF_STRING, OpenLogCommand, L"打开本地调试日志");
    AppendMenuW(menu, MF_STRING | (DebugLog::enabled.load() ? MF_CHECKED : 0), ToggleLogCommand, L"记录本地调试日志");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CheckUpdateCommand, L"检查更新…");
    AppendMenuW(menu, MF_STRING, RestoreCommand, L"恢复本程序隐藏的全部图标");
    AppendMenuW(menu, MF_STRING, ExitCommand, L"退出（恢复原图标）");
    return menu;
}
static void RootMenu() {
    DebugLog::Write(L"MENU open");
    ClosePopup();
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
#ifdef NATIVE_TEST_BUILD
static void (*testOpenTrayText)(const std::wstring&) = nullptr;
#endif
static void OpenTrayText(HWND owner, const std::wstring& path) {
#ifdef NATIVE_TEST_BUILD
    if (testOpenTrayText) {
        testOpenTrayText(path);
        return;
    }
#endif
    if ((INT_PTR)ShellExecuteW(owner, L"open", L"notepad.exe", (L"\"" + path + L"\"").c_str(), app.root.c_str(), SW_SHOWNORMAL) <= 32)
        app.LogError(L"无法打开文件：" + path);
}
static bool HandleTrayCommand(HWND owner, UINT command) {
    DebugLog::Write(L"MENU command=" + Number(command));
    switch (command) {
    case SettingsCommand:
        ShowSettings();
        return true;
    case ResourcesCommand:
    case CaptureTimer::ResourcesCommand:
        ShowResources();
        return true;
    case WallpaperCommand:
        ShowSettings(MonitorsPage);
        return true;
    case CaptureTimer::SettingsCommand:
        ShowSettings(CapturePage);
        return true;
    case CaptureTimer::CaptureNowCommand:
        CaptureTimer::QueueCapture();
        return true;
    case CaptureTimer::PauseCommand:
        CaptureTimer::TogglePause();
        return true;
    case CaptureTimer::FolderCommand:
        CaptureTimer::OpenFolder();
        return true;
    case ReapplyWallpaperCommand: {
        std::wstring error;
        if (Wallpaper::Reapply(app.root, error)) {
            WallpaperPage::Refresh(app.sheet.pages[MonitorsPage]);
        } else {
            app.LogError(error);
            MessageBoxW(owner, error.c_str(), L"重新应用壁纸", MB_ICONWARNING);
        }
        return true;
    }
    case CheckUpdateCommand:
        CheckForUpdates();
        return true;
    case ReloadCommand:
        PostMessageW(owner, RefreshApp, 0, 0);
        return true;
    case RestoreCommand:
    case IDC_RESTORE_ALL:
        RestoreAllOwnedIcons();
        return true;
    case ExitCommand:
        PostMessageW(owner, StopApp, 0, 0);
        return true;
    case EditConfigCommand:
        OpenTrayText(owner, app.ini);
        return true;
    case OpenLogCommand:
        OpenTrayText(owner, DebugLog::path);
        return true;
    case ToggleLogCommand: {
        bool previous = DebugLog::enabled.load();
        DebugLog::Write(L"DEBUG logging disabled");
        DebugLog::enabled = !previous;
        if (!SaveSettings()) {
            DebugLog::enabled             = previous;
            app.rules.config.debugLogging = previous;
            MessageBoxW(owner, L"无法保存日志开关", L"TrayGroups", MB_ICONERROR);
        } else {
            DebugLog::Write(L"DEBUG logging enabled");
        }
        return true;
    }
    default:
        return false;
    }
}
