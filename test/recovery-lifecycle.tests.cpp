#include "TrayHarness.h"

#include "TrayVisibility.tests.h"

#include "TestFiles.h"

static HWND         owner     = nullptr;
static GUID         ownedGuid = {};
static std::wstring report;
static bool         passed = true;
static void         Check(bool value, const wchar_t* label) {
    report += (value ? L"PASS " : L"FAIL ") + std::wstring(label) + L"\n";
    passed &= value;
}
static void Pump() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}
template <class Condition> static bool Until(Condition condition, DWORD timeout = 8000) {
    ULONGLONG end = GetTickCount64() + timeout;
    do {
        Pump();
        if (condition())
            return true;
        Sleep(30);
    } while (GetTickCount64() < end);
    return false;
}
static bool PresentHidden(UINT id) {
    auto all    = Explorer::ReadLocations(app.tray.recovery.records);
    bool result = false;
    for (const auto& i : all)
        if (i.owner == owner && i.id == id)
            result = (i.state & TBSTATE_HIDDEN) != 0;
    all.clear();
    return result;
}
static TrayItem FindIcon(UINT id) {
    auto     all = Explorer::ReadLocations(app.tray.recovery.records);
    TrayItem found;
    for (const auto& i : all)
        if (i.owner == owner && i.id == id)
            found = i;
    all.clear();
    return found;
}
static bool AddIcons(HINSTANCE instance) {
    WNDCLASSW wc     = {};
    wc.hInstance     = instance;
    wc.lpfnWndProc   = DefWindowProcW;
    wc.lpszClassName = L"Crli.Recovery.IsolatedOwner";
    RegisterClassW(&wc);
    owner = app.window = CreateWindowW(wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    NOTIFYICONDATAW n  = {};
    n.cbSize           = sizeof(n);
    n.hWnd             = owner;
    n.uFlags           = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_STATE;
    n.uCallbackMessage = WM_APP + 51;
    n.hIcon            = LoadIconW(nullptr, IDI_INFORMATION);
    n.dwStateMask      = NIS_HIDDEN;
    n.uID              = 8101;
    wcscpy_s(n.szTip, L"TrayGroups recovery owned test");
    if (FAILED(CoCreateGuid(&ownedGuid)))
        return false;
    n.uFlags |= NIF_GUID;
    n.guidItem = ownedGuid;
    bool ok    = Shell_NotifyIconW(NIM_ADD, &n);
    n.uFlags &= ~NIF_GUID;
    n.guidItem = {};
    n.uID      = 8102;
    n.dwState  = NIS_HIDDEN;
    wcscpy_s(n.szTip, L"TrayGroups originally hidden test");
    return Shell_NotifyIconW(NIM_ADD, &n) && ok;
}
static Hidden Record(const TrayItem& item) {
    Hidden r     = {item.runtime};
    r.path       = item.path;
    r.ownerClass = item.ownerClass;
    r.callback   = item.callback;
    r.guid       = item.guid;
    r.usesGuid   = item.usesGuid;
    return r;
}
// 只操作测试进程自己注册的图标。接收方要求在取出消息时能查到真实坐标。
static void CheckLegacyClicks(const TrayItem& icon) {
    for (int action : {0, 1, 2}) {
        const bool overflowWasOpen = ExplorerProbe().overflowOpen;
        const bool sent = app.Forward(icon, action, {});
        MSG msg{};
        std::vector<UINT> events;
        while (PeekMessageW(&msg, owner, icon.callback, icon.callback, PM_REMOVE))
            if (msg.wParam == icon.id && ExplorerProbe().lookup(owner, icon.id, {}) == S_OK)
                events.push_back((UINT)msg.lParam);
        const UINT expected = action == 0 ? WM_LBUTTONDOWN : action == 1 ? WM_LBUTTONDBLCLK : WM_RBUTTONUP;
        Check(sent && std::count(events.begin(), events.end(), expected) == 1,
              action == 0 ? L"legacy left click has a real icon position exactly once"
              : action == 1 ? L"legacy double click has a real icon position exactly once"
                            : L"legacy right click has a real icon position exactly once");
        app.Handle(owner, WM_TIMER, ReFoldTimer, 0);
        Check(PresentHidden(icon.id) && PresentHidden(8102) && app.tray.recovery.records.size() == 1 &&
                  app.tray.OwnsHidden(icon) && !app.tray.openedOverflow &&
                  (overflowWasOpen || Until([] { return !ExplorerProbe().overflowOpen; }, 1000)),
              L"after click only the borrowed icon is refolded and the journal still owns it");
    }
    KillTimer(owner, ReFoldTimer);
    app.refoldAttempts = 0;
}
static void RecreatedIconTest(HINSTANCE instance) {
    HWND            previous = CreateWindowW(ClassOf(owner).c_str(), L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    NOTIFYICONDATAW icon     = {};
    icon.cbSize              = sizeof(icon);
    icon.hWnd                = previous;
    icon.uID                 = 8103;
    icon.uFlags              = NIF_ICON | NIF_MESSAGE;
    icon.hIcon               = LoadIconW(nullptr, IDI_INFORMATION);
    icon.uCallbackMessage    = WM_APP + 52;
    const bool added         = previous && Shell_NotifyIconW(NIM_ADD, &icon);
    TrayItem   first;
    bool       registered = added && Until([&] {
                          for (const auto& candidate : Explorer::ReadLocations(app.tray.recovery.records))
                              if (candidate.owner == previous && candidate.id == icon.uID && candidate.addressKnown) {
                                  first = candidate;
                                  return true;
                              }
                          return false;
                            });
    Check(registered, L"ordinary test icon has a verified registration before recreation");
    if (registered) {
        app.tray.rules.config.iconMatch        = L"path-guid";
        app.tray.rules.config.foldIcons        = true;
        auto key                          = IconKey(first, app.tray.rules.config.iconMatch);
        app.tray.rules.config.assignments[key] = L"Test";
        app.tray.Refresh();
        Check(app.tray.recovery.records.size() == 1 && app.tray.recovery.records.front().runtime == first.runtime,
              L"initial fold records only the first window");
        Shell_NotifyIconW(NIM_DELETE, &icon);
        icon.hWnd     = owner;
        bool replaced = Shell_NotifyIconW(NIM_ADD, &icon) && Until([] { return FindIcon(8103).addressKnown; });
        app.tray.Refresh();
        Check(replaced && !PresentHidden(8103) && app.tray.rules.bindings.ruleBindings.count(key) &&
                  app.tray.rules.bindings.ruleBindings.at(key) == first.runtime,
              L"a living owner prevents auto-binding another window with the same key");
        DestroyWindow(previous);
        previous = nullptr;
        app.Handle(owner, WM_TIMER, RefreshTimer, 0);
        auto current = FindIcon(8103);
        Check(PresentHidden(8103) && app.tray.recovery.records.size() == 1 && app.tray.recovery.records.front().runtime == current.runtime &&
                  !SameRuntime(first, current) && app.tray.rules.bindings.ruleBindings.count(key) &&
                  app.tray.rules.bindings.ruleBindings.at(key) == current.runtime,
              L"refresh rebinds one verified replacement after the previous window exits");
        if (current.owner == owner && current.id == 8103 && current.callback == icon.uCallbackMessage)
            CheckLegacyClicks(current);
        else
            Check(false, L"the click fixture must belong to the test receiver");
        app.tray.RestoreHidden();
        Check(!PresentHidden(8103) && PresentHidden(8102) && app.tray.recovery.records.empty(),
              L"restore uses the new registration and leaves the originally hidden icon alone");
        app.tray.rules.ForgetRule(key);
        app.tray.icons.clear();
    }
    if (added)
        Shell_NotifyIconW(NIM_DELETE, &icon);
    if (previous)
        DestroyWindow(previous);
}
static void BatchVisibilityTests() {
    // 8101 使用 GUID，8102 在注册时已经隐藏，另外两个按窗口和编号寻址。
    NOTIFYICONDATAW icon  = {};
    icon.cbSize           = sizeof(icon);
    icon.hWnd             = owner;
    icon.uFlags           = NIF_ICON | NIF_MESSAGE;
    icon.hIcon            = LoadIconW(nullptr, IDI_INFORMATION);
    icon.uCallbackMessage = WM_APP + 53;
    for (UINT id : {8104u, 8105u}) {
        icon.uID = id;
        Check(Shell_NotifyIconW(NIM_ADD, &icon), L"register an ordinary batch icon");
    }
    app.tray.rules.config.foldIcons = true;
    app.tray.icons.clear();
    for (auto& item : app.tray.ReadTray(false)) {
        if (item.owner == owner && (item.id == 8101 || item.id == 8102 || item.id == 8104 || item.id == 8105)) {
            item.group = L"Batch";
            app.tray.icons.push_back(std::move(item));
        }
    }
    app.tray.FoldAssigned();
    Check(app.tray.recovery.records.size() == 3 && PresentHidden(8101) && PresentHidden(8102) && PresentHidden(8104) && PresentHidden(8105),
          L"one mixed batch folds three icons and excludes the pre-hidden icon from recovery");
    for (auto& item : app.tray.icons)
        if (item.id != 8105)
            item.group.clear();
    app.tray.RestoreHidden(TraySession::RestoreScope::Unassigned);
    std::vector<Hidden> journal;
    Check(ReadRecoveryFile(app.tray.recovery.path, journal) && journal.size() == 1 && journal.front().runtime.id == 8105 &&
              VisibleAtRuntime(FindIcon(8101).runtime) && VisibleAtRuntime(FindIcon(8104).runtime) && PresentHidden(8102) && PresentHidden(8105),
          L"partial ungroup restores GUID and ordinary icons, keeping just the grouped record");
    app.tray.recovery.records.clear();
    app.tray.RestoreHidden();
    Check(VisibleAtRuntime(FindIcon(8105).runtime) && PresentHidden(8102) && app.tray.recovery.records.empty(),
          L"disk-only recovery completes the batch without showing an initially hidden icon");
    for (UINT id : {8104u, 8105u}) {
        icon.uID = id;
        Shell_NotifyIconW(NIM_DELETE, &icon);
    }
    app.tray.icons.clear();
}
static void JournalTests() {
    auto a = FindIcon(8101), b = FindIcon(8102);
    a.group = b.group = L"Test";
    app.tray.icons         = {a, b};
    app.tray.recovery.records.clear();
    app.tray.rules.config.foldIcons = true;
    app.tray.FoldAssigned();
    Check(PresentHidden(8101) && PresentHidden(8102) && app.tray.recovery.records.size() == 1,
          L"only the newly hidden icon is journaled; pre-hidden icon is untouched");
    auto text = ReadText(app.tray.recovery.path);
    Check(text.find(L"WasHidden=0") != std::wstring::npos && text.find(L"Version=3") != std::wstring::npos &&
              text.find(GuidKey(ownedGuid)) != std::wstring::npos,
          L"GUID and original state are committed to version 3 journal before hiding");
    WIN32_FILE_ATTRIBUTE_DATA before = {}, after = {};
    bool                      recorded = GetFileAttributesExW(app.tray.recovery.path.c_str(), GetFileExInfoStandard, &before) != FALSE;
    app.tray.RestoreHidden(TraySession::RestoreScope::Unassigned);
    app.tray.FoldAssigned();
    Check(recorded && GetFileAttributesExW(app.tray.recovery.path.c_str(), GetFileExInfoStandard, &after) &&
              CompareFileTime(&before.ftLastWriteTime, &after.ftLastWriteTime) == 0 && PresentHidden(8101),
          L"an unchanged tray refresh keeps the durable recovery journal without rewriting it");
    app.tray.recovery.records.clear();
    app.RestoreAllOwnedIcons();
    Check(!PresentHidden(8101) && PresentHidden(8102) && app.tray.recovery.records.empty(),
          L"Restore All imports the disk journal and preserves the pre-hidden icon");
    Check(ReadText(app.tray.profilePath).find(L"custom: keep") != std::wstring::npos && ReadText(app.tray.profilePath).find(L"fold_original_icons: false") != std::wstring::npos,
          L"restore pauses folding without overwriting unrelated settings");
    Hidden missing       = Record(a);
    missing.runtime.id   = 8199;
    app.tray.recovery.records = {missing};
    app.tray.WriteRecovery();
    app.tray.recovery.records.clear();
    app.tray.RestoreHidden();
    auto pending = ReadText(app.tray.recovery.path);
    app.tray.RestoreHidden(TraySession::RestoreScope::Unassigned);
    app.tray.rules.config.foldIcons = true;
    app.tray.icons.clear();
    app.tray.FoldAssigned();
    Check(!app.tray.recovery.records.empty() && !pending.empty() && ReadText(app.tray.recovery.path).find(L"8199") != std::wstring::npos,
          L"failed startup recovery survives the following refresh instead of losing its journal");
    // Clear this test's deliberately unresolvable record.
    app.tray.recovery.records.clear();
    DeleteFileW(app.tray.recovery.path.c_str());
    app.tray.RestoreHidden();
    app.tray.icons               = {a, b};
    Hidden original         = Record(b);
    original.originalHidden = true;
    app.tray.recovery.records    = {original};
    app.tray.WriteRecovery();
    app.tray.recovery.records.clear();
    app.tray.RestoreHidden();
    Check(PresentHidden(8102) && app.tray.recovery.records.empty(), L"WasHidden=1 records never unhide a previously hidden icon");
    app.tray.recovery.records = {original};
    app.tray.WriteRecovery();
    app.tray.recovery.records.clear();
    app.tray.icons = {a, b};
    app.tray.icons[1].group.clear();
    app.tray.RestoreHidden(TraySession::RestoreScope::Unassigned);
    Check(PresentHidden(8102) && app.tray.recovery.records.empty(), L"refresh also preserves an originally hidden icon when its group is removed");
    Hidden stale = Record(b);
    stale.runtime.started--;
    app.tray.recovery.records = {stale};
    app.tray.WriteRecovery();
    app.tray.recovery.records.clear();
    app.tray.RestoreHidden();
    Check(PresentHidden(8102) && app.tray.recovery.records.empty(), L"stale process lifetime after restart cannot modify a new icon");
    bool foldCandidate = Until([&] {
        auto current = app.tray.ReadTray(false);
        auto it      = std::find_if(current.begin(), current.end(), [](const TrayItem& item) {
            return item.owner == owner && item.id == 8101 && item.addressKnown && !(item.state & TBSTATE_HIDDEN) && CommandMatches(item);
        });
        if (it == current.end())
            return false;
        a         = *it;
        a.group   = L"Test";
        a.pending = false;
        return true;
    });
    Check(foldCandidate, L"journal lock test uses a live, visible icon with a verified current address");
    app.tray.recovery.records = {Record(a)};
    app.tray.WriteRecovery();
    std::wstring committed = ReadText(app.tray.recovery.path);
    HANDLE locked = CreateFileW(app.tray.recovery.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    app.tray.icons     = {a, b};
    app.tray.rules.config.foldIcons = true;
    app.tray.FoldAssigned();
    Check(foldCandidate && locked != INVALID_HANDLE_VALUE && !app.tray.recovery.healthy && !PresentHidden(8101) &&
              ReadText(app.tray.recovery.path) == committed,
          L"journal commit failure prevents hiding and retains the previous committed file");
    if (locked != INVALID_HANDLE_VALUE)
        CloseHandle(locked);
    app.tray.recovery.records.clear();
    DeleteFileW(app.tray.recovery.path.c_str());
    app.tray.recovery.healthy = true;
    std::wstring corrupt = L"[Recovery]\nVersion=3\n[Icon1]\nIconId=8101\n";
    WriteText(app.tray.recovery.path, corrupt);
    app.tray.recovery.records.clear();
    app.tray.RestoreHidden();
    app.tray.FoldAssigned();
    Check(!app.tray.recovery.healthy && ReadText(app.tray.recovery.path) == corrupt && !PresentHidden(8101),
          L"corrupt recovery files are retained and block new hides");
    Check(!app.Handle(owner, WM_QUERYENDSESSION, 0, 0) && IsWindow(owner) && ReadText(app.tray.recovery.path) == corrupt,
          L"shutdown cannot treat an unreadable journal as an empty successful restore");
    app.Handle(owner, WM_ENDSESSION, FALSE, 0);
    DeleteFileW(app.tray.recovery.path.c_str());
    app.tray.recovery.healthy = true;
    app.tray.recovery.records.clear();
    app.tray.icons                  = {a, b};
    app.tray.rules.config.foldIcons = true;
    app.tray.FoldAssigned();
    CaptureTimer::busy = true;
    app.Handle(owner, StopApp, 0, 0);
    Check(IsWindow(owner) && !PresentHidden(8101) && app.tray.phase == TraySession::Phase::Stopping, L"exit restores icons while waiting for the capture worker");
    app.tray.Refresh();
    Check(!PresentHidden(8101), L"refresh cannot hide icons again after exit has begun");
    CaptureTimer::busy = false;
    app.Handle(owner, StopApp, 0, 0);
    Check(!IsWindow(owner) && app.tray.recovery.records.empty(), L"normal exit waits for verified restoration before destroying its window");
    app.window = owner = nullptr;
    app.tray.SetPhase(TraySession::Phase::Running);
    CaptureTimer::stopRequested = false;
    app.tray.icons.clear();
    DeleteFileW(app.tray.recovery.path.c_str());
}
static HANDLE FindGuard(DWORD parent) {
    HANDLE          snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), guard = nullptr;
    PROCESSENTRY32W e = {};
    e.dwSize          = sizeof(e);
    if (snapshot != INVALID_HANDLE_VALUE) {
        if (Process32FirstW(snapshot, &e))
            do {
                if (e.th32ParentProcessID == parent && _wcsicmp(e.szExeFile, L"TrayGroups.exe") == 0) {
                    guard = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
                    break;
                }
            } while (Process32NextW(snapshot, &e));
        CloseHandle(snapshot);
    }
    return guard;
}
static PROCESS_INFORMATION StartPortable(const std::wstring& folder, const wchar_t* args) {
    PROCESS_INFORMATION p       = {};
    STARTUPINFOW        startup = {};
    startup.cb                  = sizeof(startup);
    startup.dwFlags             = STARTF_USESHOWWINDOW;
    startup.wShowWindow         = SW_HIDE;
    std::wstring cmd            = L"\"" + folder + L"\\TrayGroups.exe\" " + args;
    CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &startup, &p);
    if (p.hThread)
        CloseHandle(p.hThread);
    return p;
}
static void PortableTests(HINSTANCE instance, const std::wstring& binary) {
    AddIcons(instance);
    Check(Until([] { return FindIcon(8101).runtime.Valid() && PresentHidden(8102); }), L"production lifecycle test icons are ready");
    auto         a = FindIcon(8101), b = FindIcon(8102);
    std::wstring folder = app.tray.root + L"\\portable";
    CaptureTimer::MakeDirectories(folder);
    Check(CopyFileW(binary.c_str(), (folder + L"\\TrayGroups.exe").c_str(), FALSE) != FALSE,
          L"production executable copied to isolated portable folder");
    std::wstring config =
        L"[Settings]\nFoldOriginalIcons=1\nDebugLogging=1\n[Icons]\n" + IconKey(a, L"path-guid") + L"=Test\n" + IconKey(b, L"path-guid") + L"=Test\n";
    DeleteFileW(Config::Path(folder).c_str());
    WriteText(folder + L"\\groups.ini", config);
    auto groupsDll = folder + L"\\plugins\\Groups.dll";
    auto detached = groupsDll + L".detached";
    for (bool crash : {true, false}) {
        PROCESS_INFORMATION p         = StartPortable(folder, L"--background");
        bool                hiddenNow = p.hProcess && Until([&] {
                             HWND  host = FindWindowW(Update::HostClass, nullptr);
                             DWORD pid  = 0;
                             if (host)
                                 GetWindowThreadProcessId(host, &pid);
                             return pid == p.dwProcessId && PresentHidden(8101);
                                        });
        Check(hiddenNow, crash ? L"production app hides the selected icon before forced termination"
                               : L"production app reopens after upgrade with its portable configuration");
        Check(!ReadText(AppPaths::Data(folder) + L"\\restore-icons.ini").empty() && ReadText(folder + L"\\restore-icons.ini").empty(),
              L"only data contains the active recovery journal");
        HANDLE guard = p.hProcess ? FindGuard(p.dwProcessId) : nullptr;
        Check(guard != nullptr, L"production recovery guard is running before hide");
        if (p.hProcess) {
            if (crash)
                TerminateProcess(p.hProcess, 42);
            else {
                HWND  host = FindWindowW(Update::HostClass, nullptr);
                DWORD pid  = 0;
                GetWindowThreadProcessId(host, &pid);
                if (pid == p.dwProcessId) {
                    PostMessageW(host, WM_COMMAND, ToggleId(PluginId::Groups), 0);
                    Check(Until([&] { return VisibleAtRuntime(a.runtime) && PresentHidden(8102); }),
                          L"disabling Groups restores the owned icon and leaves the originally hidden one alone");
                    Check(Until([&] { return MoveFileExW(groupsDll.c_str(), detached.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE; }),
                          L"disabling Groups releases the DLL even while the recovery guard waits");
                    Check(MoveFileW(detached.c_str(), groupsDll.c_str()), L"replacement DLL is available for hot reload");
                    Config::Node saved;
                    Check(Config::Read(Config::Path(folder), saved) && !saved.Plugin(L"groups").Flag(L"enabled", true) &&
                              saved.Plugin(L"groups").Flag(L"fold_original_icons") && ReadText(folder + L"\\groups.ini") == config,
                          L"the persistent plugin switch preserves the folding preference");
                    PostMessageW(host, WM_COMMAND, ToggleId(PluginId::Groups), 0);
                    Check(Until([] { return PresentHidden(8101); }), L"re-enabling Groups folds the original assignment again");
                    PostMessageW(host, StopApp, 0, 0);
                }
            }
            bool stopped = WaitForSingleObject(p.hProcess, 8000) == WAIT_OBJECT_0;
            Check(stopped, crash ? L"only the isolated app process is force-terminated" : L"production normal exit completes");
            if (!stopped)
                TerminateProcess(p.hProcess, 43);
            CloseHandle(p.hProcess);
        }
        Check(Until([&] { return VisibleAtRuntime(a.runtime) && PresentHidden(8102); }),
              crash ? L"guard restores owned icon after parent crash while pre-hidden icon stays hidden"
                    : L"normal exit restores owned icon and preserves pre-hidden icon");
        if (guard) {
            bool  done = WaitForSingleObject(guard, 8000) == WAIT_OBJECT_0;
            DWORD code = 99;
            GetExitCodeProcess(guard, &code);
            Check(done && code == 0, L"recovery guard exits successfully after cleanup");
            report += L"guard exit code=" + std::to_wstring(code) + L"\n";
            CloseHandle(guard);
        }
        Check(GetFileAttributesW((AppPaths::Data(folder) + L"\\restore-icons.ini").c_str()) == INVALID_FILE_ATTRIBUTES,
              L"production journal is cleared only after verified restore");
        Check(CopyFileW(binary.c_str(), (folder + L"\\TrayGroups.exe").c_str(), FALSE) != FALSE,
              L"upgrade can replace executable after parent and guard exit");
    }
    std::wstring previous = app.tray.recovery.path;
    app.tray.recovery.path     = AppPaths::Data(folder) + L"\\restore-icons.ini";
    app.tray.recovery.records  = {Record(a)};
    app.tray.WriteRecovery();
    app.tray.recovery.records.clear();
    NativeVisibility(a, true);
    Check(MoveFileExW(groupsDll.c_str(), detached.c_str(), MOVEFILE_REPLACE_EXISTING), L"remove Groups.dll from the test installation");
    PROCESS_INFORMATION repair   = StartPortable(folder, L"--restore");
    bool                finished = repair.hProcess && WaitForSingleObject(repair.hProcess, 8000) == WAIT_OBJECT_0;
    DWORD               code     = 99;
    if (repair.hProcess) {
        GetExitCodeProcess(repair.hProcess, &code);
        if (!finished)
            TerminateProcess(repair.hProcess, 44);
        CloseHandle(repair.hProcess);
    }
    Check(GetFileAttributesW(groupsDll.c_str()) == INVALID_FILE_ATTRIBUTES && MoveFileW(detached.c_str(), groupsDll.c_str()),
          L"emergency recovery does not reinstall a removed plugin");
    Check(finished && code == 0 && VisibleAtRuntime(a.runtime) && PresentHidden(8102),
          L"standalone --restore recovers from the INI with no resident app or guard");
    Check(GetFileAttributesW(app.tray.recovery.path.c_str()) == INVALID_FILE_ATTRIBUTES,
          L"standalone recovery verifies visibility before clearing the INI");
    app.tray.recovery.path    = previous;
    NOTIFYICONDATAW icon = {};
    icon.cbSize          = sizeof(icon);
    icon.hWnd            = owner;
    icon.uID             = 8101;
    icon.uFlags          = NIF_GUID;
    icon.guidItem        = ownedGuid;
    Shell_NotifyIconW(NIM_DELETE, &icon);
    icon.uFlags = 0;
    icon.uID    = 8102;
    Shell_NotifyIconW(NIM_DELETE, &icon);
    DestroyWindow(owner);
    owner = app.window = nullptr;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    std::wstring path = ExePath();
    path.resize(path.find_last_of(L'\\'));
    std::wstring binary = path + L"\\TrayGroups.exe";
    app.tray.root            = path + L"\\recovery-lifecycle";
    CaptureTimer::MakeDirectories(app.tray.root);
    app.tray.profilePath           = app.tray.root + L"\\groups.yml";
    app.tray.recovery.path = app.tray.root + L"\\restore-icons.ini";
    if (FindWindowW(Update::HostClass, nullptr)) {
        WriteText(app.tray.root + L"\\report.txt", L"FAIL: close the production app before lifecycle tests\n");
        return 2;
    }
    DebugLog::Initialize(app.tray.root);
    testingOwnIcons = true;
    auto before     = Explorer::ReadLocations(app.tray.recovery.records);
    Check(AddIcons(instance) && Until([] { return FindIcon(8101).runtime.Valid() && PresentHidden(8102); }),
          L"isolated visible and pre-hidden icons registered");
    RecreatedIconTest(instance);
    BatchVisibilityTests();
    WriteText(app.tray.profilePath, L"plugins:\n  groups:\n    fold_original_icons: true\n    custom: keep\n");
    JournalTests();
    PortableTests(instance, binary);
    auto after     = Explorer::ReadLocations(app.tray.recovery.records);
    bool unchanged = true;
    for (const auto& first : before)
        for (const auto& last : after)
            if (first.runtime == last.runtime && first.toolbar == last.toolbar)
                unchanged &= (first.state & TBSTATE_HIDDEN) == (last.state & TBSTATE_HIDDEN);
    Check(unchanged, L"all pre-existing user tray icon states are unchanged by these tests");
    before.clear();
    after.clear();
    WriteText(app.tray.root + L"\\report.txt", report);
    return passed ? 0 : 1;
}
