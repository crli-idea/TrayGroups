#include "TrayHarness.h"

#include "TrayVisibility.tests.h"
#include "guid-research/TrayNotifySnapshot.h"

#include "TestFiles.h"

static std::wstring PreviewGroup(const TrayIdentity::Grouping& rules, const TrayItem& icon) {
    std::vector<TrayItem> sample{icon};
    rules.Preview(sample);
    return sample.front().group;
}
static const UINT ActCallback = WM_APP + 2;
// Isolated regression harness: two icons owned by this process, no clicks on user apps.
static std::vector<std::pair<WPARAM, LPARAM>> testEvents;
static bool                                   buttonHostMessages = false;
// 模拟只在右键松开时打开菜单的 v4 应用。仅跟踪隔离图标自己的菜单。
static HMENU         testRightMenu = nullptr;
static int           menuOpened    = 0;
static void CALLBACK CloseTestMenu(HWND h, UINT, UINT_PTR id, DWORD) {
    KillTimer(h, id);
    EndMenu();
}
static LRESULT CALLBACK TestProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITMENUPOPUP && testRightMenu && (HMENU)w == testRightMenu)
        ++menuOpened;
    if (msg == ActCallback) {
        testEvents.push_back({w, l});
        bool v4 = HIWORD(l) == 701;
        if (testRightMenu && LOWORD(l) == WM_RBUTTONUP && (v4 || w == 701)) {
            // 有些旧协议程序只接受 S_OK，S_FALSE 返回的是折叠箭头的位置。
            NOTIFYICONIDENTIFIER key  = {sizeof(key), h, 701, {}};
            RECT                 rect = {};
            if (!v4 && Shell_NotifyIconGetRect(&key, &rect) != S_OK)
                return 0;
            if (auto timer = SetTimer(h, 701, 80, CloseTestMenu)) {
                TrackPopupMenu(testRightMenu, TPM_RETURNCMD, v4 ? GET_X_LPARAM(w) : rect.left, v4 ? GET_Y_LPARAM(w) : rect.top, 0, h, nullptr);
                KillTimer(h, timer);
            }
        }
        return 0;
    }
    if (buttonHostMessages && (msg == RestoreAllApp || msg == RefreshApp || msg == WM_COMMAND))
        return app.Handle(h, msg, w, l);
    if (buttonHostMessages && msg == CaptureTimer::IntegratedDone) {
        CaptureTimer::OnCompletion(w != 0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
static bool PumpUntil(size_t count) {
    DWORD start = GetTickCount();
    MSG   m;
    do {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (testEvents.size() >= count)
            return true;
        Sleep(1);
    } while (GetTickCount() - start < 1000);
    return false;
}
static int SelfTest() {
    std::wstring failures;
    auto         systemBefore = Explorer::ReadLocations(app.tray.recovery.records);
    WriteText(app.tray.root + L"\\test-progress.txt", L"creating test receiver\n");
    WNDCLASSW c     = {};
    c.lpfnWndProc   = TestProc;
    c.hInstance     = GetModuleHandleW(nullptr);
    c.lpszClassName = L"Crli.TrayGroups.Test";
    RegisterClassW(&c);
    HWND     h      = CreateWindowW(c.lpszClassName, L"", 0, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, nullptr);
    bool     pass   = true;
    POINT    p      = {134, 257};
    unsigned checks = 0;
    for (UINT version : {0u, 4u})
        for (int action = 0; action < 3; action++) {
            WriteText(app.tray.root + L"\\test-progress.txt", L"callback version=" + std::to_wstring(version) + L" action=" + std::to_wstring(action) + L"\n");
            TrayItem i;
            i.owner    = h;
            i.id       = 301;
            i.runtime  = {GetCurrentProcessId(), ProcessStart(GetCurrentProcess()), h, i.id};
            i.callback = ActCallback;
            i.version  = version;
            testEvents.clear();
            auto expected = CallbackSequence(i.id, version, action, p);
            if (!app.tray.Dispatch(i, action, p) || !PumpUntil(expected.size()) || testEvents != expected)
                pass = false;
            UINT end = version >= 4 ? (action == 2 ? WM_CONTEXTMENU : action == 1 ? WM_LBUTTONDBLCLK : NIN_SELECT) : (action == 2 ? WM_RBUTTONUP : WM_LBUTTONUP);
            if (testEvents.empty() || (version >= 4 ? LOWORD(testEvents.back().second) : (UINT)testEvents.back().second) != end)
                pass = false;
            if (version >= 4 && !testEvents.empty() &&
                (HIWORD(testEvents.back().second) != 301 || GET_X_LPARAM(testEvents.back().first) != p.x ||
                 GET_Y_LPARAM(testEvents.back().first) != p.y))
                pass = false;
            checks++;
        }
    TrayItem invalid;
    invalid.owner    = h;
    invalid.id       = 301;
    invalid.callback = ActCallback;
    testEvents.clear();
    bool rejected = !app.tray.Dispatch(invalid, 2, p);
    invalid.runtime = {GetCurrentProcessId(), ProcessStart(GetCurrentProcess()) + 1, h, invalid.id};
    MSG unexpected{};
    if (!rejected || app.tray.Dispatch(invalid, 2, p) || PeekMessageW(&unexpected, h, ActCallback, ActCallback, PM_REMOVE)) {
        pass = false;
        failures += L"callback reached an unverified or stale owner\n";
    }
    checks++;
    // Verify actual Explorer enumeration and hide/restore only on this test's icons.
    WriteText(app.tray.root + L"\\test-progress.txt", L"adding temporary notification icons\n");
    NOTIFYICONDATAW a  = {};
    a.cbSize           = sizeof(a);
    a.hWnd             = h;
    a.uID              = 401;
    a.uFlags           = NIF_MESSAGE | NIF_TIP | NIF_ICON;
    a.uCallbackMessage = ActCallback;
    a.hIcon            = LoadIconW(nullptr, IDI_INFORMATION);
    wcscpy_s(a.szTip, L"TrayGroups isolated self-test legacy");
    NOTIFYICONDATAW b = a;
    b.uID             = 402;
    wcscpy_s(b.szTip, L"TrayGroups isolated self-test v4");
    bool addedA = Shell_NotifyIconW(NIM_ADD, &a), addedB = Shell_NotifyIconW(NIM_ADD, &b);
    b.uVersion = 4;
    Shell_NotifyIconW(NIM_SETVERSION, &b);
    testingOwnIcons = true;
    WriteText(app.tray.root + L"\\test-progress.txt", L"reading Explorer icons\n");
    Sleep(100);
    auto own   = app.tray.ReadTray();
    int  found = 0;
    for (auto& i : own)
        if (i.owner == h && (i.id == 401 || i.id == 402)) {
            WriteText(app.tray.root + L"\\test-progress.txt", L"hide/restore temporary icon=" + std::to_wstring(i.id) + L"\n");
            if ((i.id == 401 && i.version != 0) || (i.id == 402 && i.version != 4))
                pass = false;
            found++;
            if (!NativeVisibility(i, true)) {
                pass = false;
                failures += L"Native hide failed: " + std::to_wstring(i.id) + L"\n";
            }
            auto after = app.tray.ReadTray();
            auto match = std::find_if(after.begin(), after.end(), [&](const TrayItem& t) { return t.owner == h && t.id == i.id; });
            if (match == after.end() || !(match->state & TBSTATE_HIDDEN))
                pass = false;
            after.clear();
            if (!NativeVisibility(i, false)) {
                pass = false;
                failures += L"Native restore failed: " + std::to_wstring(i.id) + L"\n";
            }
            after = app.tray.ReadTray();
            match = std::find_if(after.begin(), after.end(), [&](const TrayItem& t) { return t.owner == h && t.id == i.id; });
            if (match == after.end() || (match->state & TBSTATE_HIDDEN))
                pass = false;
            after.clear();
            checks++;
        }
    if (!addedA || !addedB || found != 2) {
        pass = false;
        failures += L"Missing test notification icons, owner=" + std::to_wstring((ULONG_PTR)h) + L"\n";
        for (const auto& i : own)
            if (i.runtime.pid == GetCurrentProcessId())
                failures += L"actual owner=" + std::to_wstring((ULONG_PTR)i.owner) + L" id=" + std::to_wstring(i.id) + L"\n";
    }
    own.clear();
    own = app.tray.ReadTray();
    // Exercise popup handlers directly against isolated icons, including deferred
    // single-click and WM_CONTEXTMENU for v4. The test popup stays invisible.
    for (auto& i : own)
        if (i.owner == h && (i.id == 401 || i.id == 402)) {
            app.tray.icons.push_back(i);
        }
    if (app.tray.icons.size() == 2) {
        bool matched  = CommandMatches(app.tray.icons[0]) && CommandMatches(app.tray.icons[1]);
        auto wrong    = app.tray.icons[0];
        wrong.command = app.tray.icons[1].command;
        if (!matched || CommandMatches(wrong)) {
            pass = false;
            failures += L"Toolbar identity revalidation failed\n";
        }
        checks++;
    } else
        pass = false;
    WNDCLASSW pc     = {};
    pc.lpfnWndProc   = PopupProc;
    pc.hInstance     = GetModuleHandleW(nullptr);
    pc.lpszClassName = PopupClass;
    pc.style         = CS_DBLCLKS;
    RegisterClassW(&pc);
    for (size_t n = 0; n < app.tray.icons.size(); n++)
        for (int action = 0; action < 3; action++) {
            app.panel.icons = {app.tray.icons[n]};
            testEvents.clear();
            POINT point;
            GetCursorPos(&point);
            auto expected    = CallbackSequence(app.tray.icons[n].id, app.tray.icons[n].version, action, point);
            app.panel.activate = [](const TrayItem& icon, int kind, POINT where) { app.Forward(icon, kind, where); };
            app.panel.window = CreateWindowW(PopupClass, L"", WS_POPUP, 0, 0, 420, 120, nullptr, nullptr, pc.hInstance, &app.panel);
            app.panel.list = CreateWindowW(WC_LISTVIEWW, L"", WS_CHILD | LVS_ICON, 0, 0, 420, 120, app.panel.window, nullptr, pc.hInstance, nullptr);
            NMITEMACTIVATE click = {};
            click.hdr.hwndFrom   = app.panel.list;
            click.hdr.code       = action == 0 ? NM_CLICK : action == 1 ? NM_DBLCLK : NM_RCLICK;
            click.iItem          = 0;
            SendMessageW(app.panel.window, WM_NOTIFY, 0, (LPARAM)&click);
            bool received = PumpUntil(expected.size());
            // The user can move their mouse during enumeration. Popup forwarding
            // samples the current cursor; test event semantics independently of that.
            bool equal = testEvents.size() == expected.size();
            if (equal)
                for (size_t j = 0; j < expected.size(); j++)
                    if (testEvents[j].second != expected[j].second || (app.tray.icons[n].version < 4 && testEvents[j].first != expected[j].first))
                        equal = false;
            if (!received || !equal) {
                pass = false;
                failures += L"popup id=" + std::to_wstring(app.tray.icons[n].id) + L" version=" + std::to_wstring(app.tray.icons[n].version) + L" action=" + std::to_wstring(action) +
                            L" expected=" + std::to_wstring(expected.size()) + L" actual=" + std::to_wstring(testEvents.size()) + L"\n";
                for (auto e : testEvents)
                    failures += std::to_wstring(e.first) + L"," + std::to_wstring(e.second) + L" ";
                failures += L"\nexpected: ";
                for (auto e : expected)
                    failures += std::to_wstring(e.first) + L"," + std::to_wstring(e.second) + L" ";
                failures += L"\n";
            }
            app.panel.Close();
            checks++;
        }
    std::wstring originalRecovery = app.tray.recovery.path;
    app.tray.recovery.path             = app.tray.root + L"\\test-restore.tmp";
    for (auto& i : app.tray.icons)
        i.group = L"Self-test";
    bool originalFold          = app.tray.rules.config.foldIcons;
    app.tray.rules.config.foldIcons = true;
    app.tray.FoldAssigned();
    if (app.tray.recovery.records.size() != 2) {
        pass = false;
        failures += L"Expected two hidden test icons; actual " + std::to_wstring(app.tray.recovery.records.size()) + L"\n";
    }
    auto verify = app.tray.ReadTray();
    for (auto& i : verify)
        if (i.owner == h && (i.id == 401 || i.id == 402) && !(i.state & TBSTATE_HIDDEN))
            pass = false;
    verify.clear();
    checks++;
    app.tray.RestoreHidden();
    if (!app.tray.recovery.records.empty() || GetFileAttributesW(app.tray.recovery.path.c_str()) != INVALID_FILE_ATTRIBUTES)
        pass = false;
    verify = app.tray.ReadTray();
    for (auto& i : verify)
        if (i.owner == h && (i.id == 401 || i.id == 402) && (i.state & TBSTATE_HIDDEN))
            pass = false;
    verify.clear();
    checks++;

    // Simulate loss of in-memory state and restore solely from the recovery journal.
    for (auto& item : app.tray.icons)
        item.group = L"RecoveryTest";
    app.tray.FoldAssigned();
    bool journalReady = app.tray.recovery.records.size() == 2 && GetFileAttributesW(app.tray.recovery.path.c_str()) != INVALID_FILE_ATTRIBUTES;
    app.tray.recovery.records.clear();
    app.tray.RestoreHidden();
    auto     recovered      = app.tray.ReadTray();
    bool     allRecovered   = true;
    unsigned recoveredCount = 0;
    for (const auto& item : recovered)
        if (item.owner == h && (item.id == 401 || item.id == 402)) {
            recoveredCount++;
            if (item.state & TBSTATE_HIDDEN)
                allRecovered = false;
        }
    if (!journalReady || !allRecovered || recoveredCount != 2 || GetFileAttributesW(app.tray.recovery.path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        pass = false;
        failures += L"Journal-only recovery failed\n";
    }
    checks++;
    recovered.clear();

    // A living owner with an unenumerated icon must keep its recovery journal.
    if (!app.tray.icons.empty()) {
        auto unresolved       = app.tray.icons[0];
        unresolved.id         = 62401;
        unresolved.runtime.id = 62401;
        app.tray.recovery.records.push_back({unresolved.runtime});
        app.tray.WriteRecovery();
        app.Handle(h, StopApp, 0, 0);
        if (app.tray.recovery.records.empty() || !IsWindow(h) || GetFileAttributesW(app.tray.recovery.path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            pass = false;
            failures += L"Exit lost unresolved recovery record\n";
        }
        checks++;
        app.tray.recovery.records.clear();
        DeleteFileW(app.tray.recovery.path.c_str());
        app.tray.rules.config.foldIcons = true;
        KillTimer(app.window, RestoreTimer);
        app.tray.SetPhase(TraySession::Phase::Running);
        CaptureTimer::stopRequested = false;
    }
    auto savedAssignments = app.tray.rules.config.assignments;
    auto savedPrograms    = app.tray.rules.config.programAssignments;
    auto savedPaths       = app.tray.rules.config.pathAssignments;
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    if (app.tray.icons.size() == 2) {
        auto key                          = IconKey(app.tray.icons[0], L"path-class-id");
        app.tray.rules.config.assignments[key] = L"CollisionTest";
        app.tray.rules.ResolveGroups(app.tray.icons);
        app.tray.FoldAssigned();
        HWND            duplicate     = CreateWindowW(c.lpszClassName, L"", 0, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, nullptr);
        NOTIFYICONDATAW duplicateIcon = a;
        duplicateIcon.hWnd            = duplicate;
        duplicateIcon.uID             = app.tray.icons[0].id;
        wcscpy_s(duplicateIcon.szTip, L"Isolated duplicate identity");
        bool     added        = Shell_NotifyIconW(NIM_ADD, &duplicateIcon) != FALSE;
        auto     collision    = app.tray.ReadTray();
        unsigned pendingCount = 0;
        for (const auto& item : collision)
            if ((item.owner == h || item.owner == duplicate) && item.id == duplicateIcon.uID && item.pending)
                pendingCount++;
        app.tray.icons.clear();
        app.tray.icons = std::move(collision);
        app.tray.RestoreHidden(TraySession::RestoreScope::Unassigned);
        auto after    = app.tray.ReadTray();
        bool restored = false;
        for (const auto& item : after)
            if (item.owner == h && item.id == duplicateIcon.uID)
                restored = !(item.state & TBSTATE_HIDDEN) && item.pending;
        if (!added || pendingCount != 2 || !restored || !app.tray.recovery.records.empty()) {
            pass = false;
            failures += L"live identity collision failed: id=" + std::to_wstring(duplicateIcon.uID) + L" added=" + std::to_wstring(added) + L" pending=" +
                        std::to_wstring(pendingCount) + L" restored=" + std::to_wstring(restored) + L" journal=" + std::to_wstring(app.tray.recovery.records.size()) + L" owner=" +
                        std::to_wstring((ULONG_PTR)h) + L" duplicate=" + std::to_wstring((ULONG_PTR)duplicate) + L"\n";
            for (const auto* scan : {&app.tray.icons, &after}) {
                for (const auto& item : *scan)
                    if (item.key == key || item.runtime.pid == GetCurrentProcessId())
                        failures += std::wstring(scan == &app.tray.icons ? L"before" : L"after") + L" owner=" + std::to_wstring((ULONG_PTR)item.owner) +
                                    L" state=" + std::to_wstring(item.state) + L" known=" + std::to_wstring(item.addressKnown) + L" pending=" + std::to_wstring(item.pending) +
                                    L" key=" + item.key + L"\n";
            }
        }
        checks++;
        after.clear();
        Shell_NotifyIconW(NIM_DELETE, &duplicateIcon);
        DestroyWindow(duplicate);
    } else
        pass = false;
    app.tray.rules.config.assignments        = savedAssignments;
    app.tray.rules.config.programAssignments = savedPrograms;
    app.tray.rules.config.pathAssignments    = savedPaths;
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    app.tray.rules.config.foldIcons = originalFold;
    app.tray.recovery.path          = originalRecovery;
    app.tray.icons.clear();
    own.clear();
    Shell_NotifyIconW(NIM_DELETE, &a);
    Shell_NotifyIconW(NIM_DELETE, &b);
    testingOwnIcons = false;
    // Round-trip Unicode group assignments, stable keys, and removal.
    WriteText(app.tray.root + L"\\test-progress.txt", L"configuration round-trip\n");
    auto         original  = app.tray.rules.config.assignments;
    std::wstring oldConfig = app.tray.profilePath;
    app.tray.profilePath                = app.tray.root + L"\\test-groups.tmp";
    TrayItem network;
    network.path                 = L"c:\\tools\\network.exe";
    network.process              = L"network.exe";
    network.id                   = 2;
    TrayItem notes               = network;
    notes.path                   = L"c:\\tools\\notes.exe";
    notes.id                     = 0;
    app.tray.rules.config.assignments = {{IconKey(network, app.tray.rules.config.iconMatch), L"网络"}, {IconKey(notes, app.tray.rules.config.iconMatch), L"工具"}};
    bool folded                  = app.tray.rules.config.foldIcons;
    app.tray.rules.config.foldIcons   = false;
    if (!app.tray.rules.config.Save(app.tray.profilePath))
        pass = false;
    app.tray.rules.config.assignments.clear();
    app.LoadSettings();
    if (app.tray.rules.config.assignments.size() != 2 || PreviewGroup(app.tray.rules, network) != L"网络" || app.tray.rules.config.foldIcons)
        pass = false;
    DeleteFileW(app.tray.profilePath.c_str());
    app.tray.rules.config.assignments = original;
    app.tray.profilePath                      = oldConfig;
    app.tray.rules.config.foldIcons   = folded;
    checks++;

    auto     systemAfter  = Explorer::ReadLocations(app.tray.recovery.records);
    bool     systemStates = true;
    unsigned compared     = 0;
    for (const auto& before : systemBefore) {
        if (Lower(before.process) != L"explorer.exe")
            continue;
        auto after = std::find_if(systemAfter.begin(), systemAfter.end(),
                                  [&](const TrayItem& item) { return item.runtime == before.runtime && item.toolbar == before.toolbar; });
        if (after == systemAfter.end())
            continue;
        compared++;
        if ((after->state & TBSTATE_HIDDEN) != (before.state & TBSTATE_HIDDEN)) {
            systemStates = false;
            failures += L"System icon state changed: " + FriendlyIconName(before) + L"\n";
        }
    }
    if (!systemStates || !compared)
        pass = false;
    checks++;
    systemBefore.clear();
    systemAfter.clear();
    WriteText(app.tray.root + L"\\self-test.txt",
              (pass ? L"PASS" : L"FAIL") + std::wstring(L": ") + std::to_wstring(checks) +
                  L" checks: legacy/v4 left, double, right callbacks; actual Explorer test-icon enumeration and hide/restore; Unicode settings "
                  L"round-trip; system icon visibility unchanged. No external app was clicked.\n" +
                  failures);
    DestroyWindow(h);
    return pass ? 0 : 1;
}

static bool IdentityRegression(std::wstring& report) {
    bool ok    = true;
    auto check = [&](bool result, const wchar_t* name) {
        report += (result ? L"PASS: " : L"FAIL: ") + std::wstring(name) + L"\n";
        if (!result)
            ok = false;
    };
    HMENU captureMenu = CreateRootMenu(app);
    check(GetMenuItemCount(GetSubMenu(captureMenu, 2)) == 7 && GetMenuState(captureMenu, app.plugins.CommandId(L"capture"), MF_BYCOMMAND) != (UINT)-1,
          L"scheduled capture is available as a submenu without another tray entry");
    DestroyMenu(captureMenu);
    auto previousConfig = app.tray.profilePath;
    app.tray.profilePath             = app.tray.root + L"\\default-identity.yml";
    DeleteFileW(app.tray.profilePath.c_str());
    app.LoadSettings();
    check(app.tray.rules.config.iconMatch == L"path-guid", L"new configuration defaults to full-path and actual GUID identity");
    app.tray.profilePath                    = previousConfig;
    app.tray.rules.config.iconMatch = L"path-class-id";
    app.tray.profilePath                    = app.tray.root + L"\\identity-config.yml";
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.config.iconMatch = L"path-class-id";
    TrayItem a;
    a.process                                                            = L"explorer.exe";
    a.path                                                               = L"C:\\Windows\\explorer.exe";
    a.ownerClass                                                         = L"BluetoothNotificationAreaIconWindowClass";
    a.id                                                                 = 0;
    a.tip                                                                = L"蓝牙设备";
    TrayItem b                                                           = a;
    b.ownerClass                                                         = L"VolumeWindow";
    b.tip                                                                = L"耳机: 12%";
    TrayItem c                                                           = b;
    c.path                                                               = L"D:\\Other\\explorer.exe";
    app.tray.rules.config.assignments[IconKey(a, app.tray.rules.config.iconMatch)] = L"连接";
    app.tray.rules.config.assignments[IconKey(b, app.tray.rules.config.iconMatch)] = L"音量";
    check(IconKey(a, app.tray.rules.config.iconMatch) != IconKey(b, app.tray.rules.config.iconMatch) && PreviewGroup(app.tray.rules, a) == L"连接" &&
              PreviewGroup(app.tray.rules, b) == L"音量" && PreviewGroup(app.tray.rules, c).empty(),
          L"same executable and same icon ID distinguished by owner class; different full paths stay separate");
    wchar_t systemDir[MAX_PATH] = {};
    GetSystemDirectoryW(systemDir, MAX_PATH);
    std::wstring explorerPath = std::wstring(systemDir).substr(0, std::wstring(systemDir).find_last_of(L'\\')) + L"\\explorer.exe";
    TrayItem     volume;
    volume.path       = explorerPath;
    volume.ownerClass = L"ATL@sndvolsso.dll";
    volume.id         = 100;
    TrayItem bluetooth;
    bluetooth.path       = explorerPath;
    bluetooth.ownerClass = L"BluetoothNotificationAreaIconWindowClass";
    bluetooth.id         = 0;
    check(IconKey(volume, L"path-class-id") != IconKey(bluetooth, L"path-class-id"),
          L"Explorer volume and Bluetooth icons have distinct path, window-class, and icon-ID fallback identities");
    TrayItem systemAudio       = a;
    systemAudio.ownerClass     = L"atl@sndvolsso.dll";
    systemAudio.group          = L"";
    TrayItem systemBluetooth   = a;
    systemBluetooth.ownerClass = L"BluetoothNotificationAreaIconWindowClass";
    systemBluetooth.group      = L"";
    systemAudio.tip            = L"原程序音量提示";
    systemBluetooth.tip        = L"原程序蓝牙提示";
    check(FriendlyIconName(systemAudio) == systemAudio.tip && FriendlyIconName(systemBluetooth) == systemBluetooth.tip,
          L"labels use application tips without name tables");
    systemAudio.group = L"音量";
    auto changing     = b;
    changing.tip      = L"耳机: 87%";
    changing.owner    = (HWND)0x1234;
    changing.runtime  = {42, 1000, changing.owner, changing.id};
    check(PreviewGroup(app.tray.rules, changing) == L"音量", L"dynamic tooltip and window handle do not affect default identity");
    a.ownerClass = L"ATL:0000ABCD";
    b            = a;
    b.ownerClass = L"ATL:0000DEF0";
    check(IconKey(a, app.tray.rules.config.iconMatch) == IconKey(b, app.tray.rules.config.iconMatch), L"process-specific ATL addresses normalized");
    a.ownerClass                                                         = L"Bluetooth";
    b                                                                    = a;
    app.tray.rules.config.programAssignments[L"explorer.exe"]                 = L"整程序";
    app.tray.rules.config.assignments[IconKey(a, app.tray.rules.config.iconMatch)] = L"";
    check(PreviewGroup(app.tray.rules, a).empty(), L"explicit ungrouped icon overrides broad executable rule");
    std::vector<TrayItem> ambiguous = {a, b};
    app.tray.rules.ResolveGroups(ambiguous);
    check(ambiguous[0].group.empty() && ambiguous[1].group.empty() && ambiguous[0].pending && ambiguous[1].pending,
          L"ambiguous per-icon rule blocks executable fallback and leaves both icons pending");
    std::vector<TrayItem> remaining = {a};
    app.tray.rules.ResolveGroups(remaining);
    check(remaining[0].pending && remaining[0].group.empty(), L"ambiguity stays pending after a duplicate exits");
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments[Lower(c.path)] = L"独立路径";
    check(PreviewGroup(app.tray.rules, c) == L"独立路径" && PreviewGroup(app.tray.rules, a).empty(),
          L"full-path grouping does not affect same filename elsewhere");
    app.tray.rules.config.iconMatch                                           = L"path-id";
    app.tray.rules.config.assignments[IconKey(c, app.tray.rules.config.iconMatch)] = L"按ID";
    app.tray.rules.config.iconMatch                                           = L"path-class-tip";
    app.tray.rules.config.assignments[IconKey(a, app.tray.rules.config.iconMatch)] = L"按提示";
    check(PreviewGroup(app.tray.rules, c) == L"独立路径" && PreviewGroup(app.tray.rules, a) == L"按提示", L"only the selected naming mode applies");
    a.path                                = L"C:\\test=folder\\explorer.exe";
    a.tip                                 = L"Name=first|second\nnext";
    auto escaped                          = IconKey(a, app.tray.rules.config.iconMatch);
    app.tray.rules.config.assignments[escaped] = L"转义";
    check(escaped.find(L'=') == std::wstring::npos && RulePath(escaped) == Lower(a.path),
          L"INI delimiters and multiline tooltip escaped without changing the saved path");
    WriteText(app.tray.profilePath, L"other:\n  连接: 9\n  音量: 24\n");
    app.tray.rules.config.position                                            = TrayConfig::WindowPosition{-500, 80};
    app.tray.rules.config.assignments[IconKey(c, app.tray.rules.config.iconMatch)] = L"";
    bool saved                                                           = app.tray.rules.config.Save(app.tray.profilePath);
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.LoadSettings();
    check(saved && app.tray.rules.config.assignments.count(escaped) && PreviewGroup(app.tray.rules, c).empty() &&
              ReadText(app.tray.profilePath).find(L"连接: 9\n  音量: 24") != std::wstring::npos && app.tray.rules.config.position &&
              app.tray.rules.config.position->left == -500 && app.tray.rules.config.position->top == 80 && app.tray.rules.config.iconMatch == L"path-class-tip",
          L"YAML round-trip: identities, explicit exclusions, paths, other sections and negative window coordinates");
    WriteText(app.tray.profilePath, ReadText(app.tray.profilePath) + L"\nunknown:\n  value: keep\n");
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    app.tray.rules.config.iconMatch = L"path-class-id";
    TrayItem first;
    first.path                                          = L"C:\\test\\same.exe";
    first.process                                       = L"same.exe";
    first.ownerClass                                    = L"SameClass";
    first.id                                            = 7;
    first.owner                                         = (HWND)101;
    first.callback                                      = WM_APP + 30;
    first.runtime                                       = {1234, 1000, first.owner, 7};
    TrayItem second                                     = first;
    second.owner                                        = (HWND)102;
    second.runtime.owner                                = second.owner;
    auto key                                            = IconKey(first, app.tray.rules.config.iconMatch);
    app.tray.rules.config.assignments[key]                   = L"\u5355\u4e2a";
    app.tray.rules.config.programAssignments[L"same.exe"]    = L"\u5168\u90e8";
    app.tray.rules.config.pathAssignments[Lower(first.path)] = L"\u8def\u5f84";
    std::vector<TrayItem> live                          = {first};
    app.tray.rules.ResolveGroups(live);
    check(!live[0].pending && live[0].group == L"\u5355\u4e2a" && app.tray.rules.bindings.ruleBindings.count(key),
          L"single selector binds to the current process lifetime and owning window");
    live = {second};
    app.tray.rules.ResolveGroups(live);
    check(live[0].pending && live[0].group.empty(), L"same saved selector cannot transfer to a different owning window during this run");
    auto restarted = first;
    restarted.runtime.started++;
    check(!SameRuntime(first, restarted), L"PID and window reuse across process restarts is rejected");
    auto otherId = first;
    otherId.id++;
    otherId.runtime.id = otherId.id;
    check(!SameRuntime(first, otherId), L"different tray icon IDs remain distinct at runtime");
    check(!SameRuntime(first, second), L"same path, class and icon ID still represent distinct runtime windows");
    app.tray.rules.ForgetRule(key);
    app.tray.rules.config.assignments[key] = L"\u5df2\u786e\u8ba4";
    live                              = {second};
    app.tray.rules.ResolveGroups(live);
    check(!live[0].pending && live[0].group == L"\u5df2\u786e\u8ba4", L"explicit reselection confirms a recreated icon");
    app.tray.rules.config.assignments[IconKey(second, L"path-id")] = L"\u53e6\u4e00\u7ec4";
    live                                                      = {second};
    app.tray.rules.ResolveGroups(live);
    check(!live[0].pending && live[0].group == L"\u5df2\u786e\u8ba4", L"inactive naming modes do not compete with the current selector");
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();

    WriteText(app.tray.root + L"\\identity-self-test.txt", report);
    return ok;
}
static bool SaveTestWindow(HWND h, const std::wstring& file) {
    RECT r;
    GetWindowRect(h, &r);
    int        width = r.right - r.left, height = r.bottom - r.top;
    HDC        screen = GetWindowDC(h), mem = CreateCompatibleDC(screen);
    BITMAPINFO bi              = {};
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = width;
    bi.bmiHeader.biHeight      = -height;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void*   pixels             = nullptr;
    HBITMAP bmp                = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &pixels, nullptr, 0);
    HGDIOBJ old                = SelectObject(mem, bmp);
    if (!PrintWindow(h, mem, 0))
        BitBlt(mem, 0, 0, width, height, screen, 0, 0, SRCCOPY);
    BITMAPFILEHEADER fh = {};
    fh.bfType           = 0x4d42;
    fh.bfOffBits        = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize           = fh.bfOffBits + width * height * 4;
    HANDLE out          = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD  written      = 0;
    bool   ok           = out != INVALID_HANDLE_VALUE;
    if (ok) {
        ok = WriteFile(out, &fh, sizeof(fh), &written, nullptr) && WriteFile(out, &bi.bmiHeader, sizeof(BITMAPINFOHEADER), &written, nullptr) &&
             WriteFile(out, pixels, width * height * 4, &written, nullptr);
        CloseHandle(out);
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(h, screen);
    return ok;
}

static bool HiddenPopupRegression(std::wstring& report) {
    bool ok    = true;
    auto check = [&](bool passed, const wchar_t* label) {
        report += (passed ? L"PASS: " : L"FAIL: ") + std::wstring(label) + L"\n";
        if (!passed)
            ok = false;
    };
    std::wstring oldConfig = app.tray.profilePath, oldRecovery = app.tray.recovery.path;
    app.tray.profilePath           = app.tray.root + L"\\hidden-popup-config.yml";
    app.tray.recovery.path = app.tray.root + L"\\hidden-popup-restore.ini";
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    app.tray.rules.config.iconMatch = L"path-class-id";
    app.tray.rules.config.foldIcons = true;
    testingOwnIcons            = true;
    NOTIFYICONDATAW icon       = {};
    icon.cbSize                = sizeof(icon);
    icon.hWnd                  = app.window;
    icon.uFlags                = NIF_MESSAGE | NIF_TIP | NIF_ICON;
    icon.uCallbackMessage      = ActCallback;
    icon.hIcon                 = LoadIconW(nullptr, IDI_INFORMATION);
    icon.uID                   = 701;
    wcscpy_s(icon.szTip, L"TrayGroups click then hide test");
    NOTIFYICONDATAW untouched = icon;
    untouched.uID             = 702;
    wcscpy_s(untouched.szTip, L"TrayGroups leave to Windows test");
    bool added    = Shell_NotifyIconW(NIM_ADD, &icon) && Shell_NotifyIconW(NIM_ADD, &untouched);
    icon.uVersion = 4;
    Shell_NotifyIconW(NIM_SETVERSION, &icon);
    check(added, L"isolated grouped and ungrouped test icons added");
    app.tray.rules.config.Save(app.tray.profilePath);
    app.ShowSettings();
    int      row = -1;
    TrayItem identity;
    for (size_t n = 0; n < app.sheet.edit.icons.size(); n++)
        if (app.sheet.edit.icons[n].owner == app.window && app.sheet.edit.icons[n].id == 701) {
            row            = (int)n;
            identity       = app.sheet.edit.icons[n];
            identity.image = nullptr;
        }
    check(row >= 0 && VisibleAtRuntime(identity.runtime), L"selected test icon starts visible in Windows");
    if (row >= 0) {
        ListView_SetItemState(app.sheet.list, -1, 0, LVIS_SELECTED);
        ListView_SetItemState(app.sheet.list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        // Click the icon before assigning it, then choose the Hidden group via real settings controls.
        testEvents.clear();
        app.tray.Dispatch(identity, 0, POINT{120, 120});
        PumpUntil(3);
        SetWindowTextW(app.sheet.group, L"\u9690\u85cf");
        SendMessageW(GetParent(app.sheet.group), WM_COMMAND, MAKEWPARAM(IDC_GROUP, CBN_EDITCHANGE), (LPARAM)app.sheet.group);
        SendMessageW(app.sheet.fold, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(GetDlgItem(app.sheet.window, IDC_APPLY), BM_CLICK, 0, 0);
        check(!VisibleAtRuntime(identity.runtime) && app.tray.recovery.records.size() == 1,
              L"click icon then assign Hidden and Apply really hides only that icon");
        WIN32_FILE_ATTRIBUTE_DATA before{}, after{};
        bool                      recorded = GetFileAttributesExW(app.tray.recovery.path.c_str(), GetFileExInfoStandard, &before);
        for (const auto* group : {L"Other", L"隐藏"}) {
            int selected = -1;
            for (size_t n = 0; n < app.sheet.edit.icons.size(); ++n)
                if (app.sheet.edit.icons[n].runtime == identity.runtime)
                    selected = (int)n;
            if (selected < 0) {
                recorded = false;
                break;
            }
            ListView_SetItemState(app.sheet.list, -1, 0, LVIS_SELECTED);
            ListView_SetItemState(app.sheet.list, selected, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            SetWindowTextW(app.sheet.group, group);
            SendMessageW(GetParent(app.sheet.group), WM_COMMAND, MAKEWPARAM(IDC_GROUP, CBN_EDITCHANGE), (LPARAM)app.sheet.group);
            SendMessageW(GetDlgItem(app.sheet.window, IDC_APPLY), BM_CLICK, 0, 0);
            recorded &= app.tray.recovery.records.size() == 1 && !VisibleAtRuntime(identity.runtime) &&
                        std::any_of(app.tray.icons.begin(), app.tray.icons.end(),
                                    [&](const auto& item) { return identity.runtime == item.runtime && item.group == group; });
        }
        check(recorded && GetFileAttributesExW(app.tray.recovery.path.c_str(), GetFileExInfoStandard, &after) &&
                  CompareFileTime(&before.ftLastWriteTime, &after.ftLastWriteTime) == 0,
              L"moving a folded icon between groups does not restore and hide it again");
        for (const auto& item : app.sheet.edit.icons)
            if (item.owner == app.window && item.id == 702)
                check(VisibleAtRuntime(item.runtime), L"ungrouped test icon remains visible in Windows");
        SaveTestWindow(app.sheet.window, app.tray.root + L"\\hidden-popup-assigned.bmp");
    }
    if (app.sheet.window)
        SendMessageW(app.sheet.window, WM_CLOSE, 0, 0);
    for (int action = 0; action < 3; action++) {
        // Exercise the actual T handler, not just the popup construction function.
        app.Handle(app.window, WM_APP + 8, 1, 1);
        bool onlyHidden = app.panel.icons.size() == 1 && app.panel.icons[0].owner == app.window && app.panel.icons[0].id == 701;
        check(onlyHidden && ListView_GetGroupCount(app.panel.list) == 1 && app.panel.icons.front().group == L"\u9690\u85cf",
              L"T immediately shows only hidden grouped icon and no ungrouped entry");
        if (app.panel.window && onlyHidden) {
            RedrawWindow(app.panel.window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            if (action == 0)
                SaveTestWindow(app.panel.window, app.tray.root + L"\\hidden-popup-visible.bmp");
            RECT tile = {};
            ListView_GetItemRect(app.panel.list, 0, &tile, LVIR_ICON);
            testEvents.clear();
            if (action == 2) {
                menuOpened    = 0;
                testRightMenu = CreatePopupMenu();
                AppendMenuW(testRightMenu, MF_STRING, 1, L"TrayGroups test");
            }
            LPARAM point = MAKELPARAM((tile.left + tile.right) / 2, (tile.top + tile.bottom) / 2);
            if (action == 1)
                SendMessageW(app.panel.list, WM_LBUTTONDBLCLK, MK_LBUTTON, point);
            else {
                PostMessageW(app.panel.list, action == 0 ? WM_LBUTTONDOWN : WM_RBUTTONDOWN, action == 0 ? MK_LBUTTON : MK_RBUTTON, point);
                PostMessageW(app.panel.list, action == 0 ? WM_LBUTTONUP : WM_RBUTTONUP, 0, point);
            }
            // 先处理入队的按下和松开，等列表发出 NM_CLICK 后再触发单击计时器。
            if (action == 0 && app.panel.window)
                PostMessageW(app.panel.window, WM_TIMER, SingleTimer, 0);
            auto expected  = CallbackSequence(701, 4, action, POINT{});
            bool delivered = PumpUntil(expected.size()), same = testEvents.size() == expected.size();
            if (same)
                for (size_t n = 0; n < expected.size(); n++)
                    if (testEvents[n].second != expected[n].second)
                        same = false;
            if (action == 1) {
                bool menuVisible = false;
                for (const auto& event : testEvents)
                    if (LOWORD(event.second) == NIN_SELECT)
                        menuVisible = !menuVisible;
                check(menuVisible, L"a v4 receiver that toggles its menu on selection stays open after double click");
            }
            check(delivered && same && !app.panel.window, (L"hidden popup forwards original " +
                                                           std::wstring(action == 0   ? L"left click"
                                                                        : action == 1 ? L"double click"
                                                                                      : L"right click") +
                                                           L" and closes")
                                                              .c_str());
            if (action == 2) {
                check(menuOpened == 1, L"v4 receiver listening only for right-button release opens its native menu once");
                DestroyMenu(testRightMenu);
                testRightMenu = nullptr;
            }
        } else
            app.panel.Close();
    }
    for (int action : {0, 2}) {
        app.ShowGroups();
        ListView_SetItemState(app.panel.list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        testEvents.clear();
        SendMessageW(app.panel.list, WM_KEYDOWN, action == 0 ? VK_RETURN : VK_APPS, 0);
        auto expected  = CallbackSequence(701, 4, action, POINT{});
        bool delivered = PumpUntil(expected.size()), same = testEvents.size() == expected.size();
        if (same)
            for (size_t n = 0; n < expected.size(); ++n)
                if (testEvents[n].second != expected[n].second)
                    same = false;
        check(delivered && same && !app.panel.window, action == 0
                                                          ? L"Enter forwards original left-click from selected system list item"
                                                          : L"keyboard menu key forwards original context menu from selected system list item");
    }
    app.Handle(app.window, WM_APP + 8, 1, 1);
    RECT original = {};
    if (app.panel.window) {
        RECT work = PanelWorkArea(PanelAnchor());
        SetWindowPos(app.panel.window, nullptr, work.left + 60, work.top + 60, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        GetWindowRect(app.panel.window, &original);
    }
    bool stable = app.panel.window != nullptr;
    for (int repeat = 0; repeat < 8 && app.panel.window; repeat++) {
        RECT label = {};
        ListView_GetGroupRect(app.panel.list, 0, LVGGR_HEADER, &label);
        MapWindowPoints(app.panel.list, app.panel.window, (POINT*)&label, 2);
        SendMessageW(app.panel.window, WM_LBUTTONUP, 0, MAKELPARAM(label.left + 10, label.top + 10));
        // Consume the posted rebuild without depending on the desktop cursor.
        MSG message;
        if (PeekMessageW(&message, app.panel.window, WM_APP + 20, WM_APP + 20, PM_REMOVE))
            DispatchMessageW(&message);
        RECT next = {};
        if (app.panel.window)
            GetWindowRect(app.panel.window, &next);
        if (next.left != original.left || next.top != original.top)
            stable = false;
    }
    check(stable, L"repeated Hidden tab clicks preserve popup screen position without drifting left or up");
    app.panel.Close();
    // Simulate a program revealing its own icon after receiving an operation.
    check(NativeVisibility(identity, false) && VisibleAtRuntime(identity.runtime),
          L"simulate application revealing the previously folded icon after a click");
    // 模拟工具栏中图标重新出现，但 COM 快照遗漏这一项。仅屏蔽测试进程自己的注册记录。
    testMissingRegistration = identity.runtime;
    app.tray.Refresh();
    testMissingRegistration = {};
    check(!VisibleAtRuntime(identity.runtime) && app.tray.recovery.records.size() == 1 && app.tray.OwnsHidden(identity),
          L"refresh refolds a revealed icon missing from COM without duplicating its journal");
    // 中途重新出现的图标应当立即折回，不等最后一次完整刷新。
    check(!app.tray.NeedsReFoldScan(), L"stable hidden group needs no intermediate full scan");
    check(NativeVisibility(identity, false) && app.tray.NeedsReFoldScan(), L"the state probe notices a delayed reveal");
    app.refoldAttempts = 3;
    app.Handle(app.window, WM_TIMER, ReFoldTimer, 0);
    check(!VisibleAtRuntime(identity.runtime) && app.tray.recovery.records.size() == 1,
          L"intermediate timer refolds a delayed reveal without duplicate recovery records");
    for (auto& item : app.tray.icons)
        if (item.runtime == identity.runtime)
            item.command = -1;
    check(app.tray.NeedsReFoldScan(), L"missing toolbar command requests identity revalidation");
    app.refoldAttempts = 1;
    app.Handle(app.window, WM_TIMER, ReFoldTimer, 0);
    check(!app.tray.NeedsReFoldScan() && !VisibleAtRuntime(identity.runtime), L"final scan replaces stale commands while keeping the icon folded");
    icon.uVersion = 0;
    check(Shell_NotifyIconW(NIM_SETVERSION, &icon), L"switch isolated receiver to legacy callbacks");
    bool overflowBefore = ExplorerProbe().overflowOpen;
    app.ShowGroups();
    menuOpened    = 0;
    testRightMenu = CreatePopupMenu();
    AppendMenuW(testRightMenu, MF_STRING, 1, L"TrayGroups test");
    testEvents.clear();
    if (app.panel.icons.size() == 1 && app.panel.icons[0].owner == app.window && app.panel.icons[0].id == 701)
        app.panel.PerformTile(0, 2);
    check(PumpUntil(3) && testEvents.size() == 3 && testEvents.back().first == 701 && menuOpened == 1,
          L"legacy receiver requiring a real Explorer rectangle opens one menu without retry");
    DestroyMenu(testRightMenu);
    testRightMenu = nullptr;
    app.panel.Close();
    app.Handle(app.window, WM_TIMER, ReFoldTimer, 0);
    check(!VisibleAtRuntime(identity.runtime) && app.tray.recovery.records.size() == 1, L"after the menu refold just the borrowed icon");
    check(!app.tray.openedOverflow, L"release temporary overflow ownership");
    for (int wait = 0; !overflowBefore && ExplorerProbe().overflowOpen && wait < 30; ++wait)
        Sleep(10);
    check(overflowBefore || !ExplorerProbe().overflowOpen, L"Explorer closes our temporary overflow");
    app.tray.RestoreHidden();
    app.tray.rules.config.foldIcons = false;
    app.tray.Refresh();
    app.ShowGroups();
    check(app.panel.icons.empty(), L"paused folding does not duplicate visible Windows icons in T");
    app.panel.Close();
    app.ShowGroups();
    check(app.panel.icons.empty() && ListView_GetGroupCount(app.panel.list) == 0, L"empty-group requests never expose Windows-owned ungrouped icons");
    app.panel.Close();
    app.tray.RestoreHidden();
    check(VisibleAtRuntime(identity.runtime) && app.tray.recovery.records.empty() &&
              GetFileAttributesW(app.tray.recovery.path.c_str()) == INVALID_FILE_ATTRIBUTES,
          L"all hidden test icons restored and recovery journal removed");
    KillTimer(app.window, ReFoldTimer);
    app.refoldAttempts = 0;
    Shell_NotifyIconW(NIM_DELETE, &icon);
    Shell_NotifyIconW(NIM_DELETE, &untouched);
    testingOwnIcons = false;
    app.tray.icons.clear();
    app.sheet.edit.icons.clear();
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    app.tray.profilePath           = oldConfig;
    app.tray.recovery.path = oldRecovery;
    app.LoadSettings();
    return ok;
}

static bool GuidRegression(std::wstring& report) {
    bool ok    = true;
    auto check = [&](bool passed, const wchar_t* label) {
        report += (passed ? L"PASS: " : L"FAIL: ") + std::wstring(label) + L"\n";
        if (!passed)
            ok = false;
    };
    auto previousRecovery = app.tray.recovery.path;
    app.tray.recovery.path     = app.tray.root + L"\\guid-test-restore.ini";
    auto actual           = app.tray.ReadTray();
    auto snapshot         = TrayGuid::ReadSnapshot();
    for (const auto& item : actual)
        if (item.usesGuid && !(item.state & TBSTATE_HIDDEN)) {
            GUID resolved = {};
            check(GuidResearch::FindLiveGuid(snapshot, item.owner, item.id, item.path, resolved) && IsEqualGUID(resolved, item.guid),
                  L"live GUID comes from generic Explorer metadata");
            check(!GuidResearch::FindLiveGuid(snapshot, item.owner, item.id, item.path + L".wrong", resolved),
                  L"wrong executable path cannot claim a live GUID");
        }
    actual.clear();
    bool oldFold               = app.tray.rules.config.foldIcons;
    app.tray.rules.config.foldIcons = true;
    testingOwnIcons            = true;
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    GUID guid = {};
    check(SUCCEEDED(CoCreateGuid(&guid)), L"generate random GUID without a program lookup");
    app.tray.rules.config.iconMatch = L"path-guid";
    NOTIFYICONDATAW icon       = {};
    icon.cbSize                = sizeof(icon);
    icon.hWnd                  = app.window;
    icon.uID                   = 703;
    icon.guidItem              = guid;
    icon.uFlags                = NIF_GUID | NIF_ICON | NIF_TIP | NIF_MESSAGE;
    icon.hIcon                 = LoadIconW(nullptr, IDI_INFORMATION);
    icon.uCallbackMessage      = ActCallback;
    wcscpy_s(icon.szTip, L"TrayGroups GUID hiding regression");
    SetLastError(ERROR_SUCCESS);
    bool  added    = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    DWORD addError = added ? ERROR_SUCCESS : GetLastError();
    icon.uVersion  = 4;
    Shell_NotifyIconW(NIM_SETVERSION, &icon);
    app.tray.icons.clear();
    app.tray.icons = app.tray.ReadTray();
    TrayItem identity;
    bool     found = false;
    for (const auto& item : app.tray.icons)
        if (item.owner == app.window && item.id == 703) {
            identity       = item;
            identity.image = nullptr;
            found          = true;
        }
    report += L"GUID registration: added=" + std::to_wstring(added) + L" win32=" + std::to_wstring(addError) + L" found=" + std::to_wstring(found) + L"\n";
    check(added && found && identity.usesGuid, L"GUID-addressed tray icon is recognized separately from owner and numeric ID");
    if (found) {
        auto key           = IconKey(identity, L"path-guid");
        auto changed       = identity;
        changed.ownerClass = L"ChangedClass";
        changed.id         = 904;
        changed.owner      = (HWND)987;
        changed.tip        = L"Different tooltip";
        check(key.find(L"path-guid|") == 0 && key == IconKey(changed, L"path-guid"),
              L"path plus GUID ignores callback window, numeric ID and tooltip changes");
        changed = identity;
        changed.guid.Data1 ^= 1;
        check(key != IconKey(changed, L"path-guid"), L"two GUID icons from the same executable have different persisted identities");
        changed      = identity;
        changed.path = L"D:\\Other\\Program.exe";
        check(key != IconKey(changed, L"path-guid"), L"same GUID under a different executable path is a distinct persisted identity");
        changed          = identity;
        changed.usesGuid = false;
        check(IconKey(changed, L"path-guid") == IconKey(changed, L"path-class-id"),
              L"missing GUID falls back to existing path class and numeric ID instead of inventing one");
        app.tray.rules.config.assignments[IconKey(identity, L"path-class-id")] = L"GUID group";
        app.tray.rules.ResolveGroups(app.tray.icons);
        check(PreviewGroup(app.tray.rules, identity).empty(), L"old class-id rules are not aliases for the default GUID key");
        app.tray.rules.config.assignments.clear();
        app.tray.rules.config.iconMatch        = L"path-guid";
        app.tray.rules.config.assignments[key] = L"GUID group";
        auto oldConfig                    = app.tray.profilePath;
        app.tray.profilePath                           = app.tray.root + L"\\guid-identity.yml";
        bool saved                        = app.tray.rules.config.Save(app.tray.profilePath);
        app.tray.rules.config.assignments.clear();
        app.LoadSettings();
        check(saved && app.tray.rules.config.iconMatch == L"path-guid" && PreviewGroup(app.tray.rules, identity) == L"GUID group",
              L"path plus GUID matching mode and assignment persist through INI save and load");
        app.tray.profilePath = oldConfig;
        app.tray.rules.ResolveGroups(app.tray.icons);
        app.tray.FoldAssigned();
        check(app.tray.recovery.records.size() == 1 && !VisibleAtRuntime(identity.runtime),
              L"GUID-addressed tray icon really hides through Shell notification state API");
        app.panel.Close();
        app.ShowGroups();
        bool present = false;
        for (const auto& icon : app.panel.icons)
            if (icon.owner == app.window && icon.id == 703)
                present = true;
        check(present, L"GUID hidden icon appears in T popup");
        app.panel.Close();
        testEvents.clear();
        POINT pos      = {100, 100};
        bool  sent     = app.Forward(identity, 2, pos);
        auto  expected = CallbackSequence(703, 4, 2, pos);
        check(sent && PumpUntil(expected.size()) && testEvents == expected, L"GUID hidden icon retains original right-click callback");
        app.tray.RestoreHidden();
        check(app.tray.recovery.records.empty() && VisibleAtRuntime(identity.runtime), L"GUID-addressed tray icon restores normally");
        app.tray.Refresh();
        check(app.tray.recovery.records.size() == 1 && !VisibleAtRuntime(identity.runtime), L"GUID-addressed icon folds again after restore");
        app.tray.recovery.records.clear();
        app.tray.RestoreHidden();
        check(VisibleAtRuntime(identity.runtime) && GetFileAttributesW(app.tray.recovery.path.c_str()) == INVALID_FILE_ATTRIBUTES,
              L"GUID icon restores from persisted journal after in-memory state is lost");
    }
    app.tray.RestoreHidden();
    Shell_NotifyIconW(NIM_DELETE, &icon);
    app.tray.icons.clear();
    testingOwnIcons            = false;
    app.tray.rules.config.foldIcons = oldFold;
    app.tray.recovery.path          = previousRecovery;
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.bindings.pendingRules.clear();
    app.tray.rules.bindings.ruleBindings.clear();
    app.LoadSettings();
    return ok;
}

#include "TrayInspector.tests.h"

#include "NativeTrayPanel.tests.h"

#include "WallpaperPage.tests.h"

#include "SettingsButtons.tests.h"
#include "SettingsLayout.tests.h"

static int UiSelfTest(bool layoutOnly) {
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&common);
    app.icon        = MakeAppIcon();
    WNDCLASSW c     = {};
    c.hInstance     = GetModuleHandleW(nullptr);
    c.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    c.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    c.hIcon         = app.icon;
    c.lpfnWndProc   = PopupProc;
    c.lpszClassName = PopupClass;
    c.style         = CS_DBLCLKS;
    RegisterClassW(&c);
    c.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    c.lpfnWndProc   = TestProc;
    c.lpszClassName = L"Crli.TrayGroups.UiReceiver";
    RegisterClassW(&c);
    app.window      = CreateWindowW(c.lpszClassName, L"", 0, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, nullptr);
    CaptureTimer::MakeDirectories(app.tray.root + L"\\native-ui-capture");
    CaptureTimer::Initialize(app.window, app.tray.root + L"\\native-ui-capture", {});
    CaptureTimer::OnSessionChange(WTS_SESSION_UNLOCK); // 按钮样例只调用模拟编码器。
    KillTimer(app.window, CaptureTimer::IntegratedTimer);
    if (layoutOnly) {
        app.tray.profilePath = app.tray.root + L"\\layout-test.yml";
        std::wstring report;
        app.ShowSettings();
        if (!app.sheet.window) {
            WriteText(app.tray.root + L"\\layout-test.txt", L"FAIL: settings window creation failed\n");
            return 1;
        }
        bool ok = CheckLayoutSample(report);
        ok &= SettingsLayoutRegression(report);
        SendMessageW(app.sheet.window, WM_SYSCOMMAND, SC_CLOSE, 0);
        ok &= !app.sheet.window && !app.sheet.images;
        ok &= NativePanelRegression(report);
        WriteText(app.tray.root + L"\\layout-test.txt", report);
        CaptureTimer::Shutdown();
        DestroyWindow(app.window);
        return ok ? 0 : 1;
    }
    UINT         testDpi = GetDpiForWindow(app.window);
    std::wstring report;
    bool         ok    = IdentityRegression(report);
    auto         check = [&](bool result, const wchar_t* name) {
        report += (result ? L"PASS: " : L"FAIL: ") + std::wstring(name) + L"\n";
        if (!result)
            ok = false;
    };
    app.tray.profilePath = app.tray.root + L"\\ui-test-config.yml";
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.config.iconMatch = L"path-class-id";
    app.tray.rules.config.position.reset();
    if (!HiddenPopupRegression(report))
        ok = false;
    if (!GuidRegression(report))
        ok = false;
    if (!PreHiddenPanelRegression(report))
        ok = false;
    if (!InspectorRegression(report))
        ok = false;
    app.tray.profilePath = app.tray.root + L"\\ui-test-config.yml";
    app.tray.rules.config.assignments.clear();
    app.tray.rules.config.programAssignments.clear();
    app.tray.rules.config.pathAssignments.clear();
    app.tray.rules.config.foldIcons = false;
    app.tray.rules.config.iconMatch = L"path-class-id";
    app.tray.rules.config.position.reset();
    app.tray.rules.config           = TrayConfig::Settings{};
    app.tray.rules.config.foldIcons = false;
    app.tray.rules.config.iconMatch = L"path-class-id";
    app.tray.rules.config.Save(app.tray.profilePath);
    app.ShowSettings();
    check(app.sheet.window && IsWindowVisible(app.sheet.window) && ListView_GetItemCount(app.sheet.list) > 0,
          L"settings window visible with detected program icons");
    if (!app.sheet.window || ListView_GetItemCount(app.sheet.list) == 0) {
        WriteText(app.tray.root + L"\\ui-self-test.txt", report);
        return 1;
    }
    check(TabCtrl_GetItemCount(PropSheet_GetTabControl(app.sheet.window)) == SettingsPageCount && IsWindowVisible(app.sheet.pages[0]) &&
              !IsWindowVisible(app.sheet.pages[1]) && !IsWindowVisible(app.sheet.pages[2]),
          L"six system property pages with only the current page visible");
    check(SendMessageW(app.sheet.window, WM_GETICON, ICON_SMALL, 0) != 0, L"settings window has the T application icon");
    check((GetWindowLongPtrW(GetDlgItem(app.sheet.window, IDC_APPLY), GWL_STYLE) & BS_TYPEMASK) != BS_OWNERDRAW,
          L"standard property sheet buttons use system painting");
    check(IsAppThemed() && IsThemeActive(), L"common controls v6 visual styles are enabled");
    HDC     fontDc            = GetDC(app.sheet.group);
    HFONT   settingsFont      = (HFONT)SendMessageW(app.sheet.group, WM_GETFONT, 0, 0);
    HGDIOBJ oldFont           = SelectObject(fontDc, settingsFont);
    wchar_t face[LF_FACESIZE] = {};
    GetTextFaceW(fontDc, LF_FACESIZE, face);
    SelectObject(fontDc, oldFont);
    ReleaseDC(app.sheet.group, fontDc);
    report += L"SettingsFont=" + std::wstring(face) + L"\n";

    std::set<std::wstring> explorerKeys;
    unsigned               explorerCount  = 0;
    bool                   explorerUnique = true;
    std::wstring           inventory;
    for (const auto& i : app.sheet.edit.icons)
        if (Lower(i.process) == L"explorer.exe") {
            auto key = IconKey(i, L"path-class-id");
            if (!explorerKeys.insert(key).second)
                explorerUnique = false;
            explorerCount++;
            inventory += Escape(i.tip) + L"\t" + key + L"\n";
        }
    WriteText(app.tray.root + L"\\explorer-identities.tsv", inventory);
    check(explorerCount < 2 || explorerUnique, L"actual Explorer-hosted icons have distinct persisted identities");

    // Use synthetic explorer rows for deterministic UI edits. Never click a user app.
    TrayItem a;
    a.process       = L"explorer.exe";
    a.path          = L"C:\\Windows\\explorer.exe";
    a.ownerClass    = L"Bluetooth";
    a.id            = 0;
    a.tip           = L"蓝牙";
    TrayItem b      = a;
    b.ownerClass    = L"Volume";
    b.tip           = L"音量";
    TrayItem d      = a;
    d.path          = L"D:\\Other\\explorer.exe";
    app.sheet.Fill(std::vector<TrayItem>{a, b, d});
    ListView_SetItemState(app.sheet.list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    COMBOBOXINFO box = {};
    box.cbSize       = sizeof(box);
    bool editable    = GetComboBoxInfo(app.sheet.group, &box) && box.hwndItem && IsWindowEnabled(box.hwndItem);
    check(editable, L"group name edit accepts keyboard input");
    if (editable) {
        SetWindowTextW(app.sheet.group, L"");
        SetFocus(box.hwndItem);
        for (wchar_t ch : std::wstring(L"测试分组"))
            SendMessageW(box.hwndItem, WM_CHAR, ch, 1);
        wchar_t text[128];
        GetWindowTextW(app.sheet.group, text, 128);
        check(std::wstring(text) == L"测试分组" && app.sheet.editing, L"Chinese group name via WM_CHAR");
        NMLISTVIEW change   = {};
        change.hdr.hwndFrom = app.sheet.list;
        change.hdr.code     = LVN_ITEMCHANGED;
        change.iItem        = 0;
        change.uChanged     = LVIF_STATE;
        change.uOldState    = LVIS_SELECTED;
        change.uNewState    = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(GetParent(app.sheet.list), WM_NOTIFY, IDC_ICON_LIST, (LPARAM)&change);
        GetWindowTextW(app.sheet.group, text, 128);
        check(std::wstring(text) == L"测试分组", L"list focus does not erase typed group name");
    }
    app.sheet.Select(1);
    app.sheet.Select(2);
    app.sheet.Select(0);
    check(ControlText(app.sheet.group) == L"测试分组" && app.sheet.editing, L"switching tabs preserves unsaved Chinese group input");
    check(app.sheet.ApplyGroupEdit() && PreviewGroup(app.sheet.edit.draft, a) == L"测试分组" && PreviewGroup(app.sheet.edit.draft, b).empty() &&
              PreviewGroup(app.sheet.edit.draft, d).empty() && app.sheet.edit.draft.config.programAssignments.empty(),
          L"default edit changes only selected explorer icon");
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_WIDTH, 480, FALSE);
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_ICON_SIZE, 32, FALSE);
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_COLUMNS, 5, FALSE);
    check(IsWindowEnabled(GetDlgItem(app.sheet.window, IDC_APPLY)), L"editing appearance enables the system Apply button");
    app.tray.rules.config.position = TrayConfig::WindowPosition{140, 100};
    RECT expected             = app.sheet.Placement();
    SetWindowPos(app.sheet.window, nullptr, expected.left, expected.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    app.sheet.RememberPosition();
    auto beforeClose = ReadText(app.tray.profilePath);
    SetWindowTextW(app.sheet.group, L"不保存的分组");
    SendMessageW(app.sheet.pages[GroupsPage], WM_COMMAND, MAKEWPARAM(IDC_GROUP, CBN_EDITCHANGE), (LPARAM)app.sheet.group);
    check(app.sheet.ApplyGroupEdit() && PreviewGroup(app.sheet.edit.draft, a) == L"不保存的分组" && ReadText(app.tray.profilePath) == beforeClose,
          L"editing again changes only the draft before closing");
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_WIDTH, 540, FALSE);
    SendMessageW(app.sheet.window, WM_CLOSE, 0, 0);
    app.LoadSettings();
    check(app.tray.rules.config.panel.width != 540, L"cancel discards unapplied panel appearance edits");
    check(PreviewGroup(app.tray.rules, a).empty() && ReadText(app.tray.profilePath).find(L"不保存的分组") == std::wstring::npos,
          L"closing remembers position without saving unapplied group edits");
    app.ShowSettings();
    RECT actual;
    GetWindowRect(app.sheet.window, &actual);
    check(actual.left == expected.left && actual.top == expected.top, L"settings restores exact previous screen position after reopening");
    check(ImageList_GetImageCount(app.sheet.images) == ListView_GetItemCount(app.sheet.list), L"one icon image per actual detected row");
    if (!SettingsLayoutRegression(report))
        ok = false;
    RECT tabBounds, pageBounds;
    GetWindowRect(PropSheet_GetTabControl(app.sheet.window), &tabBounds);
    GetWindowRect(app.sheet.pages[0], &pageBounds);
    check(pageBounds.top > tabBounds.top + MulDiv(15, GetDpiForWindow(app.sheet.window), 96), L"tab labels remain above the page content");
    // 上一个样例关闭了第二个窗口。此时“应用”禁用，从可用的“确定”按钮验证真实焦点移动。
    SetActiveWindow(app.sheet.window);
    auto start = GetDlgItem(app.sheet.window, IDOK);
    SendMessageW(app.sheet.window, WM_NEXTDLGCTL, (WPARAM)start, TRUE);
    MSG key{};
    key.hwnd    = GetFocus();
    key.message = WM_KEYDOWN;
    key.wParam  = VK_TAB;
    bool startedOnOk = key.hwnd == start && IsWindowEnabled(start);
    bool handled = app.sheet.Process(key);
    check(startedOnOk && handled && GetFocus() != start && IsChild(app.sheet.window, GetFocus()) && IsWindowEnabled(GetFocus()),
          L"Tab moves focus from OK to another enabled property sheet control");
    auto openMemory = NativeResources::Read();
    report += L"SettingsOpenPrivateWorkingSetBytes=" + std::to_wstring(openMemory.privateWorking) + L"\n";
    check(openMemory.privateWorking < 7 * 1048576, L"open settings private working set is below 7 MiB");
    bool previousFold          = app.tray.rules.config.foldIcons;
    app.tray.rules.config.foldIcons = false;
    SendMessageW(app.sheet.fold, BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageW(GetParent(app.sheet.fold), WM_COMMAND, MAKEWPARAM(IDC_FOLD, BN_CLICKED), (LPARAM)app.sheet.fold);
    SendMessageW(app.sheet.window, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(app.sheet.window, IDC_APPLY), TRUE);
    MSG applyKey     = {};
    applyKey.hwnd    = GetFocus();
    applyKey.message = WM_KEYDOWN;
    applyKey.wParam  = VK_RETURN;
    check(app.sheet.Process(applyKey) != FALSE, L"system Apply button retains native Enter-key behavior");
    check(app.sheet.window && ReadText(app.tray.profilePath).find(L"fold_original_icons: false") != std::wstring::npos &&
              !IsWindowEnabled(GetDlgItem(app.sheet.window, IDC_APPLY)),
          L"Apply persists settings and refreshes the native dialog");
    app.tray.rules.config.foldIcons = previousFold;
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_WIDTH, 480, FALSE);
    SetDlgItemInt(app.sheet.pages[1], IDC_PANEL_COLUMNS, 5, FALSE);
    unsigned oldInterval     = CaptureTimer::api.preferences().intervalMinutes;
    unsigned changedInterval = oldInterval == 15 ? 20 : 15;
    SetDlgItemInt(app.sheet.pages[2], IDC_CAPTURE_INTERVAL, changedInterval, FALSE);
    SendMessageW(GetDlgItem(app.sheet.window, IDC_APPLY), BM_CLICK, 0, 0);
    check(app.tray.rules.config.panel.width == 480 && app.tray.rules.config.panel.columns == 5 &&
              CaptureTimer::api.preferences().intervalMinutes == changedInterval,
          L"one system Apply commits panel dimensions and capture interval from different pages");
    app.ShowSettings(2);
    check(TabCtrl_GetCurSel(PropSheet_GetTabControl(app.sheet.window)) == 2 && IsWindowVisible(app.sheet.pages[2]),
          L"capture settings command selects the existing capture property page");
    SetDlgItemInt(app.sheet.pages[2], IDC_CAPTURE_INTERVAL, changedInterval + 1, FALSE);
    UpdateWindow(app.sheet.window);
    SaveTestWindow(app.sheet.window, app.tray.root + L"\\settings-preview.bmp");
    wchar_t realCapture[2] = {};
    if (GetEnvironmentVariableW(L"TRAYGROUPS_TEST_REAL_CAPTURE", realCapture, 2)) {
        auto captureContext = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        auto file = CaptureTimer::Capture(CaptureTimer::settings);
        check(!file.empty(), L"real desktop capture succeeds while the native settings sheet stays open");
        report += L"RealCapturePeakPrivateWorkingSetBytes=" + std::to_wstring(CaptureTimer::capturePeak.load()) + L"\n";
        check(CaptureTimer::capturePeak.load() < 7 * 1048576, L"capture sampled peak with settings open stays below 7 MiB");
        auto metadata = ReadText(AppPaths::Data(CaptureTimer::root) + L"\\last-capture.json");
        check(metadata.find(L"\"file\":" + Json(file)) != std::wstring::npos, L"capture metadata points to the new image");
        NativeHandles::Handle image(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        unsigned char         header[24] = {};
        DWORD                 count      = 0;
        bool                  read       = image && ReadFile(image, header, sizeof(header), &count, nullptr) && count == sizeof(header);
        auto                  number     = [&](int n) {
            return (unsigned(header[n]) << 24) | (unsigned(header[n + 1]) << 16) | (unsigned(header[n + 2]) << 8) | header[n + 3];
        };
        check(read && header[0] == 137 && header[1] == 'P' && header[2] == 'N' && header[3] == 'G' &&
                  number(16) == unsigned(GetSystemMetrics(SM_CXVIRTUALSCREEN)) && number(20) == unsigned(GetSystemMetrics(SM_CYVIRTUALSCREEN)),
              L"real PNG dimensions cover the physical virtual desktop across all monitors");
        report += L"RealCaptureDesktop=" + std::to_wstring(number(16)) + L"x" + std::to_wstring(number(20)) + L"\n";
        SetThreadDpiAwarenessContext(captureContext);
    }
    SetFocus(GetDlgItem(app.sheet.window, IDCANCEL));
    key.hwnd   = GetFocus();
    key.wParam = VK_ESCAPE;
    app.sheet.Process(key);
    check(!app.sheet.window, L"Escape closes the modeless settings dialog");
    check(CaptureTimer::api.preferences().intervalMinutes == changedInterval, L"Cancel discards unapplied capture interval changes");
    for (int closePage = 0; closePage < SettingsPageCount; ++closePage) {
        app.ShowSettings(closePage);
        HWND closing = app.sheet.window;
        SendMessageW(closing, WM_SYSCOMMAND, SC_CLOSE, 0);
        check(!app.sheet.window && !IsWindow(closing), (L"title-bar X / SC_CLOSE destroys settings page " + std::to_wstring(closePage)).c_str());
        if (app.sheet.window)
            SendMessageW(app.sheet.window, WM_CLOSE, 0, 0);
    }
    app.ShowSettings();
    SendMessageW(app.sheet.window, WM_COMMAND, IDOK, 0);
    check(!app.sheet.window, L"standard OK applies and destroys the modeless property sheet");
    if (app.sheet.window)
        SendMessageW(app.sheet.window, WM_CLOSE, 0, 0);
    // Real Explorer icons owned only by the test: exactly one T despite many groups.
    app.plugins.Configure(app, app.LoadSettings().value(), false);
    testingOwnIcons = true;
    WaitForButtonIcon(1);
    auto tray  = app.tray.ReadTray();
    int  count = 0;
    for (const auto& i : tray)
        if (i.owner == app.window)
            count++;
    check(app.plugins.TrayActive() && count == 1 && std::any_of(tray.begin(), tray.end(), [](const auto& i) { return i.owner == app.window && i.id == 1; }),
          L"exactly one T tray entry; no numbered group icon");
    tray.clear();
    testingOwnIcons = false;
    if (!SettingsButtonsRegression(report))
        ok = false;
    if (!NativePanelRegression(report))
        ok = false;
    app.panel.Close();
    app.plugins.Shutdown();
    DestroyWindow(app.window);
    app.window  = nullptr;
    auto memory = NativeResources::Read();
    report += L"PrivateWorkingSetBytes=" + std::to_wstring(memory.privateWorking) + L"\n";
    WriteText(app.tray.root + L"\\ui-self-test.txt", report);
    WriteText(app.tray.root + L"\\ui-self-test-" + std::to_wstring(testDpi) + L".txt", report);
    app.icon = nullptr;
    return ok ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR command, int) {
    app.tray.root = ExePath();
    app.tray.root.resize(app.tray.root.find_last_of(L'\\'));
    app.tray.profilePath           = app.tray.root + L"\\groups.yml";
    app.tray.recovery.path = app.tray.root + L"\\restore-icons.ini";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring mode = Trim(command ? command : L"");
    if (mode == L"--ui96" || mode == L"--layout96")
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
    if (mode == L"--layout" || mode == L"--layout96")
        return UiSelfTest(true);
    return mode == L"--ui" || mode == L"--ui96" ? UiSelfTest(false) : SelfTest();
}
