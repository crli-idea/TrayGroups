#pragma once
#include <functional>

// 只操作本进程注册的图标与隔离配置。按钮使用 BM_CLICK，关闭走 SC_CLOSE 和消息预处理。
static std::atomic<unsigned> buttonCaptureCount{0};
static std::wstring buttonFolderRequest, buttonExpectedKey;
static int buttonModalMode = 0;
static bool buttonModalOk = true;
static constexpr const wchar_t *ButtonFixtureTip = L"TrayGroups settings buttons isolated fixture";
static bool ButtonCapture(const CaptureTimer::Preferences &) {
    ++buttonCaptureCount;
    return true;
}
static void ButtonFolder(const std::wstring &path) {
    buttonFolderRequest = path;
}
static HWND ButtonDialog(const wchar_t *title) {
    struct Search {
        const wchar_t *title;
        HWND result = nullptr;
    } search{title};
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND window, LPARAM data) -> BOOL {
            auto &search = *(Search *)data;
            wchar_t text[256] = {}, cls[64] = {};
            GetWindowTextW(window, text, 256);
            GetClassNameW(window, cls, 64);
            if (!wcscmp(cls, L"#32770") && !wcscmp(text, search.title))
                search.result = window;
            return TRUE;
        },
        (LPARAM)&search);
    return search.result;
}
static void CALLBACK ButtonModalTimer(HWND, UINT, UINT_PTR timer, DWORD) {
    HWND dialog = ButtonDialog(buttonModalMode < 3 ? L"图标详情" : L"失效规则管理");
    if (!dialog)
        return;
    KillTimer(nullptr, timer);
    if (buttonModalMode < 3) {
        wchar_t text[16384] = {};
        GetDlgItemTextW(dialog, IDC_DETAIL_TEXT, text, 16384);
        buttonModalOk &= std::wstring(text).find(buttonExpectedKey) != std::wstring::npos;
        if (buttonModalMode == 1)
            SendMessageW(GetDlgItem(dialog, IDOK), BM_CLICK, 0, 0);
        else
            SendMessageW(dialog, WM_SYSCOMMAND, SC_CLOSE, 0);
    } else {
        HWND list = GetDlgItem(dialog, IDC_RULE_LIST);
        buttonModalOk &= ListView_GetItemCount(list) == 1;
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
        SendMessageW(GetDlgItem(dialog, IDC_RULE_DELETE), BM_CLICK, 0, 0);
        buttonModalOk &= ListView_GetItemCount(list) == 1;
        SendMessageW(GetDlgItem(dialog, IDC_RULE_REFRESH), BM_CLICK, 0, 0);
        buttonModalOk &= ListView_GetItemCount(list) == 1;
        if (buttonModalMode == 5) {
            HWND targets = GetDlgItem(dialog, IDC_RULE_TARGET);
            int selected = -1;
            for (int n = 0; n < (int)SendMessageW(targets, CB_GETCOUNT, 0, 0); ++n) {
                int length = (int)SendMessageW(targets, CB_GETLBTEXTLEN, n, 0);
                std::wstring text(length + 1, L'\0');
                SendMessageW(targets, CB_GETLBTEXT, n, (LPARAM)text.data());
                if (text.find(ButtonFixtureTip) != std::wstring::npos)
                    selected = n;
            }
            buttonModalOk &= selected >= 0;
            SendMessageW(targets, CB_SETCURSEL, selected, 0);
            SendMessageW(GetDlgItem(dialog, IDC_RULE_REBIND), BM_CLICK, 0, 0);
        } else
            SendMessageW(GetDlgItem(dialog, IDC_RULE_DELETE), BM_CLICK, 0, 0);
        buttonModalOk &= ListView_GetItemCount(list) == 0;
        if (buttonModalMode == 4)
            SendMessageW(dialog, WM_SYSCOMMAND, SC_CLOSE, 0);
        else
            SendMessageW(GetDlgItem(dialog, buttonModalMode == 3 ? IDCANCEL : IDOK), BM_CLICK, 0,
                         0);
    }
}
static bool PumpButtonMessages(const std::function<bool()> &done) {
    DWORD start = GetTickCount();
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (!app.sheet.Process(message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (done())
            return true;
        Sleep(1);
    } while (GetTickCount() - start < 2500);
    return false;
}
static bool WaitForButtonIcon(UINT id) {
    // Shell_NotifyIcon 的返回不代表 Explorer 已完成工具栏更新，等待可扫描的注册状态。
    return PumpButtonMessages([&] {
        auto tray = app.tray.ReadTray(false);
        return std::any_of(tray.begin(), tray.end(), [&](const TrayItem &icon) {
            return icon.owner == app.window && icon.id == id;
        });
    });
}

static std::wstring trayTextRequest;
static void RecordTrayText(const std::wstring &path) {
    trayTextRequest = path;
}
static void CollectMenuCommands(HMENU menu, std::set<UINT> &commands) {
    for (int index = 0; index < GetMenuItemCount(menu); ++index) {
        if (auto submenu = GetSubMenu(menu, index))
            CollectMenuCommands(submenu, commands);
        else if (UINT id = GetMenuItemID(menu, index); id && id != (UINT)-1)
            commands.insert(id);
    }
}
static bool TrayMenuRegression(std::wstring &report, const TrayItem &fixture, bool hasFixture) {
    bool ok = true;
    auto check = [&](bool value, const wchar_t *name) {
        report += (value ? L"PASS: " : L"FAIL: ") + std::wstring(name) + L"\n";
        ok &= value;
    };
    auto menu = CreateRootMenu(app);
    std::set<UINT> commands, selected;
    CollectMenuCommands(menu, commands);
    auto choose = [&](UINT command) {
        if (!commands.count(command))
            return false;
        selected.insert(command);
        SendMessageW(app.window, WM_COMMAND, command, 0);
        return true;
    };
    auto previousRequests = Update::testRequests;
    check(choose(IDC_CHECK_UPDATE) && Update::testRequests == previousRequests + 1,
          L"tray update command starts one manual check");
    check(choose(SettingsCommand) && app.sheet.window && TabCtrl_GetCurSel(PropSheet_GetTabControl(app.sheet.window)) == 0,
          L"tray Settings opens the grouping page");
    check(choose(IDC_CAPTURE_SETTINGS) && TabCtrl_GetCurSel(PropSheet_GetTabControl(app.sheet.window)) == 2,
          L"tray Capture Settings selects the screenshot page");
    check(choose(WallpaperCommand) && TabCtrl_GetCurSel(PropSheet_GetTabControl(app.sheet.window)) == 4,
          L"tray Wallpaper opens the wallpaper page");
    auto resource = [] { return ButtonDialog(L"TrayGroups · 资源占用"); };
    check(choose(IDC_RESOURCES) && IsWindowVisible(resource()), L"tray Resources shows the process information window");
    auto previousResource = resource();
    check(choose(CaptureResourcesCommand) && resource() == previousResource && IsWindowVisible(resource()) &&
              ControlText(GetDlgItem(resource(), IDC_DETAIL_TEXT)).find(L"最近截图采样峰值") != std::wstring::npos,
          L"both menu entries share one resource window including screenshot memory");
    if (auto dialog = resource())
        SendMessageW(dialog, WM_SYSCOMMAND, SC_CLOSE, 0);

    auto previousLogging = DebugLog::enabled.load();
    check(choose(ToggleLogCommand) && DebugLog::enabled.load() != previousLogging,
          L"tray logging toggle switches the runtime preference");
    TrayConfig::Settings saved;
    saved.Load(app.tray.profilePath);
    auto updatedMenu = CreateRootMenu(app);
    check(saved.debugLogging == DebugLog::enabled.load() &&
              bool(GetMenuState(updatedMenu, ToggleLogCommand, MF_BYCOMMAND) & MF_CHECKED) ==
                  saved.debugLogging,
          L"logging preference persists and the menu checkmark matches");
    DestroyMenu(updatedMenu);
    choose(ToggleLogCommand);

    testOpenTrayText = RecordTrayText;
    trayTextRequest.clear();
    check(choose(EditConfigCommand) && trayTextRequest == app.tray.profilePath,
          L"tray Edit Config requests the active groups.yml");
    auto logPath = DebugLog::path;
    DebugLog::Initialize(app.tray.root);
    check(choose(OpenLogCommand) && trayTextRequest == DebugLog::path,
          L"tray Open Log requests the active debug log");
    DebugLog::path = logPath;
    testOpenTrayText = nullptr;
    auto changed = app.tray.rules.config;
    changed.panel.width = 502;
    changed.iconMatch = L"path-class-tip";
    check(changed.Save(app.tray.profilePath) && choose(ReloadCommand) &&
              PumpButtonMessages([] { return app.tray.rules.config.panel.width == 502; }) &&
              GetDlgItemInt(app.sheet.pages[1], IDC_PANEL_WIDTH, nullptr, FALSE) == 502 &&
              SendMessageW(app.sheet.match, CB_GETCURSEL, 0, 0) == 2 &&
              app.sheet.edit.draft.config.iconMatch == changed.iconMatch,
          L"tray Reload updates settings, visible fields and the draft in an already open sheet");
    if (app.sheet.window)
        SendMessageW(app.sheet.window, WM_SYSCOMMAND, SC_CLOSE, 0);

    auto paused = CaptureTimer::paused;
    auto locked = CaptureTimer::locked;
    CaptureTimer::paused = false;
    CaptureTimer::locked = false;
    check(choose(PauseCommand) && CaptureTimer::paused,
          L"tray Pause disables scheduled screenshots");
    updatedMenu = CreateRootMenu(app);
    HMENU captureMenu = GetSubMenu(updatedMenu, 2);
    wchar_t status[80] = {};
    GetMenuStringW(captureMenu, 0, status, 80, MF_BYPOSITION);
    check((GetMenuState(captureMenu, PauseCommand, MF_BYCOMMAND) & MF_CHECKED) &&
              std::wstring(status).find(L"暂停") != std::wstring::npos,
          L"paused capture menu shows its checkmark and paused status");
    DestroyMenu(updatedMenu);
    check(choose(PauseCommand) && !CaptureTimer::paused,
          L"tray Pause can resume the schedule");
    auto encoder = CaptureTimer::testCapture;
    CaptureTimer::testCapture = ButtonCapture;
    unsigned captures = buttonCaptureCount.load();
    check(choose(IDC_CAPTURE_NOW) && PumpButtonMessages([&] {
              return buttonCaptureCount == captures + 1 && !CaptureTimer::IsBusy();
          }),
          L"tray Capture Now calls the screenshot worker and receives completion");
    CaptureTimer::testCapture = encoder;
    CaptureTimer::testOpenFolder = ButtonFolder;
    buttonFolderRequest.clear();
    check(choose(IDC_CAPTURE_FOLDER) &&
              buttonFolderRequest == CaptureTimer::api.preferences().directory,
          L"tray Open Folder requests the configured screenshot directory");
    CaptureTimer::testOpenFolder = nullptr;
    CaptureTimer::paused = paused;
    CaptureTimer::locked = locked;

    auto image = app.tray.root + L"\\menu-wallpaper.bmp";
    auto defaults = app.tray.profilePath;
    auto savedDefaults = ReadText(defaults);
    bool wallFixture = WallpaperTest::MakeImage(image) &&
                       WriteText(defaults, L"plugins:\n  wallpaper:\n    by_resolution:\n      640x480: menu-wallpaper.bmp\n");
    if (wallFixture) {
        WallpaperTest::Backend backend;
        WallpaperTest::snapshot = WallpaperTest::Fixture(L"");
        check(choose(ReapplyWallpaperCommand) && WallpaperTest::reads == 1 &&
                  WallpaperTest::writes.size() == 2 &&
                  WallpaperTest::snapshot.monitors[0].image == image &&
                  WallpaperTest::snapshot.monitors[1].image == image,
              L"tray Reapply Wallpaper restores both connected displays from one monitor read");
    } else
        check(false, L"tray wallpaper fixture");
    WriteText(defaults, savedDefaults);
    DeleteFileW(image.c_str());

    // 只隐藏本测试自己的图标，再用菜单恢复。
    app.tray.rules.config.iconMatch = L"path-class-id";
    app.tray.rules.config.foldIcons = true;
    app.tray.Refresh(true);
    bool previouslyHidden = hasFixture && !VisibleAtRuntime(fixture.runtime);
    check(choose(IDC_RESTORE_ALL) && previouslyHidden && VisibleAtRuntime(fixture.runtime) &&
              !app.tray.rules.config.foldIcons && app.tray.recovery.records.empty(),
          L"tray Restore All restores the test icon and pauses folding");
    MSG exit = {};
    check(choose(ExitCommand) && PeekMessageW(&exit, app.window, StopApp, StopApp, PM_REMOVE),
          L"tray Exit requests the normal restore-and-shutdown path");
    for (UINT id = PluginToggleBase; id < PluginToggleBase + PluginCount; ++id)
        check(commands.erase(id) == 1, L"plugin toggle present in the menu");
    check(commands.erase(TrayIconToggle) == 1, L"tray icon DLL toggle present");
    check(commands == selected, L"all enabled tray feature commands were exercised");
    report +=
        L"TrayMenuCoverage=" + std::to_wstring(selected.size()) + L"/" + std::to_wstring(commands.size()) + L"\n";
    DestroyMenu(menu);
    return ok;
}

static bool SettingsButtonsRegression(std::wstring &report) {
    bool ok = true;
    auto check = [&](bool value, const wchar_t *name) {
        report += (value ? L"PASS: " : L"FAIL: ") + std::wstring(name) + L"\n";
        ok &= value;
    };
    auto previous = app.tray.rules.config;
    auto previousMatch = app.tray.rules.bindings;
    auto previousRecovery = app.tray.recovery.path;
    app.tray.recovery.path = app.tray.root + L"\\buttons-recovery.ini";
    app.tray.rules.config = TrayConfig::Settings{};
    app.tray.rules.config.iconMatch = L"path-class-id";
    app.tray.rules.config.foldIcons = false;
    app.tray.rules.config.Save(app.tray.profilePath);
    NOTIFYICONDATAW notification = {};
    notification.cbSize = sizeof(notification);
    notification.hWnd = app.window;
    notification.uID = 751;
    notification.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    notification.hIcon = app.icon;
    notification.uCallbackMessage = ActCallback;
    wcscpy_s(notification.szTip, ButtonFixtureTip);
    testingOwnIcons = buttonHostMessages = true;
    bool added = Shell_NotifyIconW(NIM_ADD, &notification) != FALSE;
    check(added, L"button fixture registers only this test process's icon");
    check(WaitForButtonIcon(notification.uID),
          L"Explorer completes the button fixture registration before UI actions");
    app.ShowSettings();
    std::set<std::pair<int, int>> inventory, clicked;
    for (int page = -1; page < SettingsPageCount; ++page) {
        HWND parent = page < 0 ? app.sheet.window : app.sheet.pages[page];
        for (HWND child = GetWindow(parent, GW_CHILD); child;
             child = GetWindow(child, GW_HWNDNEXT)) {
            wchar_t cls[32] = {};
            GetClassNameW(child, cls, 32);
            auto type = GetWindowLongPtrW(child, GWL_STYLE) & BS_TYPEMASK;
            if (!wcscmp(cls, L"Button") && (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) &&
                (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON || type == BS_AUTOCHECKBOX))
                inventory.insert({page, GetDlgCtrlID(child)});
        }
    }
    auto click = [&](int page, int id) {
        if (page >= 0)
            app.sheet.Select(page);
        HWND button = GetDlgItem(page < 0 ? app.sheet.window : app.sheet.pages[page], id);
        bool available = button && IsWindowEnabled(button);
        if (available) {
            clicked.insert({page, id});
            SendMessageW(button, BM_CLICK, 0, 0);
        }
        return available;
    };
    auto requests = Update::testRequests;
    SendMessageW(app.sheet.pages[5], WM_COMMAND, MAKEWPARAM(IDC_CHECK_UPDATE, BN_SETFOCUS), (LPARAM)GetDlgItem(app.sheet.pages[5], IDC_CHECK_UPDATE));
    check(Update::testRequests == requests && !IsWindowEnabled(GetDlgItem(app.sheet.window, IDC_APPLY)),
          L"Focus notifications neither start an update nor enable Apply");
    check(click(5, IDC_CHECK_UPDATE) && Update::testRequests == requests + 1,
          L"About starts the same update check as the tray menu");
    MSG menuRequest{};
    check(click(5, IDC_FEATURE_MENU) && PeekMessageW(&menuRequest,app.window,WM_COMMAND,WM_COMMAND,PM_REMOVE) &&
              menuRequest.wParam == IDC_FEATURE_MENU, L"About requests the menu independently of the tray icon");
    app.sheet.Select(0);
    auto selectFixture = [&]() -> int {
        for (int n = 0; n < (int)app.sheet.edit.icons.size(); ++n)
            if (app.sheet.edit.icons[n].owner == app.window && app.sheet.edit.icons[n].id == notification.uID) {
                ListView_SetItemState(app.sheet.list, -1, 0, LVIS_SELECTED);
                ListView_SetItemState(app.sheet.list, n, LVIS_SELECTED | LVIS_FOCUSED,
                                      LVIS_SELECTED | LVIS_FOCUSED);
                return n;
            }
        return -1;
    };
    int row = selectFixture();
    check(row >= 0, L"settings list includes the isolated fixture");
    TrayItem fixture;
    if (row >= 0)
        fixture = app.sheet.edit.icons[row];
    buttonExpectedKey = IconKey(fixture, app.sheet.edit.draft.config.iconMatch);
    auto stale = fixture;
    stale.id += 100000;
    auto staleKey = IconKey(stale, app.sheet.edit.draft.config.iconMatch);
    auto modal = [&](int mode, int id) {
        buttonModalMode = mode;
        buttonModalOk = true;
        auto timer = SetTimer(nullptr, 0, 40, ButtonModalTimer);
        bool opened = timer && click(0, id);
        if (timer)
            KillTimer(nullptr, timer);
        return opened && buttonModalOk;
    };
    if (row >= 0) {
        check(modal(1, IDC_ICON_DETAILS),
              L"Icon Details button opens the selected icon and its Close button works");
        check(modal(2, IDC_ICON_DETAILS),
              L"Icon Details child window also closes through its title-bar X");
        app.sheet.edit.draft.config.assignments[staleKey] = L"按钮测试组";
        check(modal(3, IDC_MANAGE_RULES) && app.sheet.edit.draft.config.assignments.count(staleKey),
              L"Rule Manager refresh/delete work and Cancel rejects staged deletion");
        check(modal(4, IDC_MANAGE_RULES) && app.sheet.edit.draft.config.assignments.count(staleKey),
              L"Rule Manager title-bar X rejects staged deletion");
        check(
            modal(5, IDC_MANAGE_RULES) && !app.sheet.edit.draft.config.assignments.count(staleKey) &&
                app.sheet.edit.draft.config.assignments[buttonExpectedKey] == L"按钮测试组",
            L"Rule Manager rebind and OK stage the selected live icon without saving prematurely");
        selectFixture();
        SendMessageW(app.sheet.pages[0], WM_COMMAND, MAKEWPARAM(IDC_UNGROUP, BN_KILLFOCUS), (LPARAM)GetDlgItem(app.sheet.pages[0], IDC_UNGROUP));
        check(app.sheet.edit.draft.config.assignments[buttonExpectedKey] == L"按钮测试组", L"Leaving the Ungroup button keeps the selected group");
        check(click(0, IDC_UNGROUP) && app.sheet.edit.draft.config.assignments[buttonExpectedKey].empty() &&
                  VisibleAtRuntime(fixture.runtime),
              L"Ungroup button changes only the selected draft icon");
        SetWindowTextW(app.sheet.group, L"按钮测试组");
        app.sheet.editing = true;
    }
    bool names = IsDlgButtonChecked(app.sheet.pages[1], IDC_PANEL_NAMES) == BST_CHECKED;
    bool footer = IsDlgButtonChecked(app.sheet.pages[1], IDC_PANEL_CAPTURE) == BST_CHECKED;
    click(1, IDC_PANEL_NAMES);
    click(1, IDC_PANEL_CAPTURE);
    click(3, IDC_FOLD);
    check(click(-1, IDC_APPLY) && app.sheet.window && app.tray.rules.config.panel.showNames != names &&
              app.tray.rules.config.panel.showCapture != footer && app.tray.rules.config.foldIcons,
          L"both appearance checkboxes, Fold checkbox and Apply persist their new values");
    check(row < 0 || !VisibleAtRuntime(fixture.runtime),
          L"Apply really hides only the grouped fixture");
    check(click(3, IDC_RESTORE_ALL) && PumpButtonMessages([&] { return app.tray.recovery.records.empty(); }) &&
              (row < 0 || VisibleAtRuntime(fixture.runtime)) && !app.tray.rules.config.foldIcons &&
              IsDlgButtonChecked(app.sheet.pages[3], IDC_FOLD) == BST_UNCHECKED,
          L"Restore All button restores owned icons, pauses folding and unchecks the Fold control");
    check(click(3, IDC_RESOURCES) && IsWindowVisible(ButtonDialog(L"TrayGroups · 资源占用")),
          L"Resources button opens the process resource window");
    if (HWND window = ButtonDialog(L"TrayGroups · 资源占用")) {
        SendMessageW(window, WM_SYSCOMMAND, SC_CLOSE, 0);
        check(!ButtonDialog(L"TrayGroups · 资源占用") && !IsWindow(window),
              L"Resources child window closes through its title-bar X");
    }
    auto encoder = CaptureTimer::testCapture;
    CaptureTimer::testCapture = ButtonCapture;
    buttonCaptureCount = 0;
    check(click(2, IDC_CAPTURE_NOW) && PumpButtonMessages([] { return !CaptureTimer::IsBusy(); }) &&
              buttonCaptureCount == 1 &&
              CaptureTimer::api.status(false).find(L"已保存") != std::wstring::npos,
          L"Capture Now button completes one worker request and updates visible capture status");
    CaptureTimer::testCapture = encoder;
    CaptureTimer::testOpenFolder = ButtonFolder;
    buttonFolderRequest.clear();
    auto directory = CaptureTimer::settings.directory;
    auto firstDirectory = app.tray.root + L"\\buttons-first-folder-" + std::to_wstring(GetTickCount64());
    CaptureTimer::settings.directory = firstDirectory;
    check(click(2, IDC_CAPTURE_FOLDER) && buttonFolderRequest == firstDirectory &&
              (GetFileAttributesW(firstDirectory.c_str()) != INVALID_FILE_ATTRIBUTES &&
               (GetFileAttributesW(firstDirectory.c_str()) & FILE_ATTRIBUTE_DIRECTORY)),
          L"Open Folder button creates the first-use output directory before requesting Explorer");
    CaptureTimer::settings.directory = directory;
    RemoveDirectoryW(firstDirectory.c_str());
    CaptureTimer::testOpenFolder = nullptr;
    static std::wstring folderName;
    folderName = L"测试 目录 " + std::to_wstring(GetTickCount64());
    auto selectedPath = app.tray.root + L"\\" + folderName;
    bool created = CreateDirectoryW(selectedPath.c_str(),nullptr) != FALSE;
    static bool navigated;
    static SIZE_T pickerMemory;
    navigated=false;
    auto pickTimer = SetTimer(nullptr,0,80,[](HWND,UINT,UINT_PTR id,DWORD){
        auto dlg = ButtonDialog(L"选择保存目录");
        if (!dlg)
            return;
        KillTimer(nullptr,id);
        pickerMemory = NativeResources::Read().privateWorking;
        SetDlgItemTextW(dlg,10,app.tray.root.c_str());
        SendDlgItemMessageW(dlg,13,BM_CLICK,0,0);
        auto enter=[&]{
            auto list=GetDlgItem(dlg,11);
            auto row=SendMessageW(list,LB_FINDSTRINGEXACT,-1,(LPARAM)folderName.c_str());
            if(row==LB_ERR)
                return false;
            SendMessageW(list,LB_SETCURSEL,row,0);
            SendMessageW(dlg,WM_COMMAND,MAKEWPARAM(11,LBN_DBLCLK),(LPARAM)list);
            return ControlText(GetDlgItem(dlg,10))==app.tray.root+L"\\"+folderName;
        };
        bool ok=enter();
        SendDlgItemMessageW(dlg,12,BM_CLICK,0,0);
        navigated=ok && ControlText(GetDlgItem(dlg,10))==app.tray.root && enter();
        SendDlgItemMessageW(dlg,navigated?IDOK:IDCANCEL,BM_CLICK,0,0);
    });
    check(click(2, IDC_CAPTURE_BROWSE) && navigated && app.sheet.HasChanges() &&
              ControlText(GetDlgItem(app.sheet.pages[2], IDC_CAPTURE_DIRECTORY)) == selectedPath &&
              CaptureTimer::settings.directory == directory, L"folder picker navigates Unicode paths and changes only the draft");
    KillTimer(nullptr,pickTimer);
    report += L"FolderPickerPrivateWorkingSetBytes="+std::to_wstring(pickerMemory)+L"\n";
    check(pickerMemory && pickerMemory<7*1048576,L"folder picker with settings open stays below 7 MiB");
    SetDlgItemTextW(app.sheet.pages[2], IDC_CAPTURE_DIRECTORY, directory.c_str());
    if (created)
        RemoveDirectoryW(selectedPath.c_str());
    if (!WallpaperPageButtons(report))
        ok = false;
    clicked.insert({4, IDC_WALL_IDENTIFY});
    clicked.insert({4, IDC_WALL_REFRESH});
    clicked.insert({4, IDC_WALL_BROWSE});
    clicked.insert({4, IDC_WALL_DEFAULT});
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_WIDTH, 480, FALSE);
    Update::child = CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Update::childId = GetCurrentProcessId();
    MSG stop{};
    check(IsWindowEnabled(GetDlgItem(app.sheet.window,IDC_APPLY)) &&
          !app.Handle(app.window,Update::RequestExit,Update::childId,0) &&
          !PeekMessageW(&stop,app.window,StopApp,StopApp,PM_REMOVE),
          L"an update cannot close the tray while edits are pending");
    Update::child.Reset();
    check(click(-1, IDCANCEL) && !app.sheet.window && app.tray.rules.config.panel.width != 480,
          L"Cancel button destroys the sheet and discards unapplied changes");
    app.ShowSettings();
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_WIDTH, 460, FALSE);
    check(click(-1, IDOK) && !app.sheet.window && app.tray.rules.config.panel.width == 460,
          L"OK button applies changes then destroys the sheet");
    check(clicked == inventory,
          L"every push button and checkbox in all six settings pages was clicked");
    report += L"SettingsButtonCoverage=" + std::to_wstring(clicked.size()) + L"/" +
              std::to_wstring(inventory.size()) + L"\n";
    for (int page = 0; page < SettingsPageCount; ++page) {
        app.ShowSettings(page);
        HWND window = app.sheet.window;
        SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_WIDTH, 570, FALSE);
        if (page % 2) {
            MSG close = {};
            close.hwnd = window;
            close.message = WM_SYSCOMMAND;
            close.wParam = SC_CLOSE;
            if (!app.sheet.Process(close))
                DispatchMessageW(&close);
        } else if (page == 2)
            SendMessageW(window, WM_SYSKEYDOWN, VK_F4, ((LPARAM)1 << 29) | 1);
        else
            SendMessageW(window, WM_SYSCOMMAND, SC_CLOSE, 0);
        bool closed = PumpButtonMessages([&] { return !IsWindow(window); });
        check(closed && !app.sheet.window && !IsWindow(window) && app.tray.rules.config.panel.width == 460 &&
                  !app.sheet.images && app.sheet.edit.icons.empty() && !app.sheet.list && !app.sheet.group &&
                  !app.sheet.pages[page] && app.sheet.edit.draft.bindings.ruleBindings.empty() &&
                  app.sheet.edit.draft.config.assignments.empty() && IsWindow(app.window),
              (L"X closes page " + std::to_wstring(page) +
               L", discards edits and releases handles through system/message-loop paths")
                  .c_str());
        if (app.sheet.window)
            DestroyWindow(app.sheet.window);
    }
    app.tray.rules.config.panel.showCapture = true;
    app.tray.rules.config.Save(app.tray.profilePath);
    app.ShowGroups();
    SendMessageW(GetDlgItem(app.panel.window, IDC_CAPTURE_SETTINGS), BM_CLICK, 0, 0);
    check(PumpButtonMessages([] { return app.sheet.window != nullptr; }) && !app.panel.window &&
              TabCtrl_GetCurSel(PropSheet_GetTabControl(app.sheet.window)) == 2,
          L"T panel Screenshot Settings button opens the unified capture property page");
    if (app.sheet.window)
        SendMessageW(app.sheet.window, WM_SYSCOMMAND, SC_CLOSE, 0);
    CaptureTimer::testCapture = ButtonCapture;
    unsigned captures = buttonCaptureCount.load();
    app.ShowGroups();
    SendMessageW(GetDlgItem(app.panel.window, IDC_CAPTURE_NOW), BM_CLICK, 0, 0);
    check(PumpButtonMessages(
              [&] { return buttonCaptureCount > captures && !CaptureTimer::IsBusy(); }) &&
              !app.panel.window,
          L"T panel Capture Now button closes the panel and completes a worker request");
    CaptureTimer::testCapture = encoder;
    if (row >= 0) {
        app.tray.rules.config.foldIcons = true;
        app.tray.rules.config.Save(app.tray.profilePath);
        app.tray.Refresh(true);
        bool hiddenFixture = !VisibleAtRuntime(fixture.runtime);
        app.ShowGroups();
        SendMessageW(GetDlgItem(app.panel.window, IDC_RESTORE_ALL), BM_CLICK, 0, 0);
        check(hiddenFixture &&
                  PumpButtonMessages([&] { return app.tray.recovery.records.empty() && !app.tray.rules.config.foldIcons; }) &&
                  VisibleAtRuntime(fixture.runtime) && !app.panel.window,
              L"T panel Restore All button restores its hidden fixture and pauses folding");
    }
    app.panel.Close();
    if (!TrayMenuRegression(report, fixture, row >= 0))
        ok = false;
    app.tray.RestoreHidden();
    if (added)
        Shell_NotifyIconW(NIM_DELETE, &notification);
    buttonHostMessages = testingOwnIcons = false;
    app.tray.recovery.path = previousRecovery;
    app.tray.rules.config = previous;
    app.tray.rules.bindings = previousMatch;
    app.tray.rules.config.Save(app.tray.profilePath);
    app.tray.icons.clear();
    return ok;
}
