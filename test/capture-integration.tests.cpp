#include "TrayHarness.h"

#include "TestFiles.h"
#include "WallpaperTestSupport.h"

static bool                  outcome = true;
static std::atomic<unsigned> captures{0};
static std::atomic<int>      workerPriority{THREAD_PRIORITY_ERROR_RETURN};
static bool                  FakeCapture(const CaptureTimer::Preferences&) {
    ++captures;
    workerPriority = GetThreadPriority(GetCurrentThread());
    return outcome;
}
static LRESULT CALLBACK Receiver(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == CaptureTimer::IntegratedDone || msg == WM_COMMAND)
        return app.Handle(h, msg, w, l);
    return DefWindowProcW(h, msg, w, l);
}
static bool WaitForCompletion() {
    ULONGLONG end = GetTickCount64() + 5000;
    while (CaptureTimer::IsBusy() && GetTickCount64() < end) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(1);
    }
    return !CaptureTimer::IsBusy();
}
template <class Check> static void CheckTrayScanning(Check check, std::wstring& report) {
    INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    HWND toolbar = CreateWindowExW(0, TOOLBARCLASSNAMEW, L"", WS_CHILD, 0, 0, 0, 0, app.window, nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(toolbar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    std::vector<RemoteTrayData> records(24);
    std::vector<TBBUTTON>       buttons(24);
    HICON                       image = LoadIconW(nullptr, IDI_INFORMATION);
    for (size_t n = 0; n < records.size(); n++) {
        records[n]           = {(uint64_t)app.window, (UINT)n + 100, WM_APP + 50, 0, 4, (uint64_t)image};
        buttons[n].idCommand = (int)n + 100;
        buttons[n].fsState   = TBSTATE_ENABLED;
        buttons[n].fsStyle   = BTNS_BUTTON;
        buttons[n].dwData    = (DWORD_PTR)&records[n];
        buttons[n].iString   = (INT_PTR)L"Isolated tray scan test";
    }
    bool ready      = toolbar && SendMessageW(toolbar, TB_ADDBUTTONSW, buttons.size(), (LPARAM)buttons.data());
    testingOwnIcons = true;
    auto     scan   = [&](bool images) { return ScanTestToolbar(toolbar, images); };
    auto     light = scan(false), full = scan(true);
    bool     equal       = ready && light.size() == 24 && full.size() == 24;
    unsigned lightImages = 0, fullImages = 0;
    for (size_t n = 0; n < light.size() && n < full.size(); n++) {
        equal &= SameRuntime(light[n], full[n]) && light[n].tip == full[n].tip && light[n].state == full[n].state &&
                 IconKey(light[n], app.tray.rules.config.iconMatch) == IconKey(full[n], app.tray.rules.config.iconMatch);
        lightImages += light[n].image != nullptr;
        fullImages += full[n].image != nullptr;
    }
    check(equal, L"metadata scan preserves all 24 icon identities, tips and visibility states");
    check(equal && lightImages == 0 && fullImages == 24, L"background scan creates no icon copies; UI scan retains all images");
    if (equal) {
        // 使用真实隔离工具栏和模拟 Shell 查询，复现溢出区收起时返回 S_FALSE 的场景。
        auto               item = light[7];
        TrayGuid::Snapshot snapshot;
        snapshot.created = snapshot.registered = snapshot.unregistered = S_OK;
        TrayPanel::Probe probe{false, [](HWND, UINT, const GUID& g) -> HRESULT { return IsEqualGUID(g, GUID_NULL) ? S_FALSE : E_FAIL; },
                               CommandMatches};
        Hidden           record{item.runtime};
        record.path       = item.path;
        record.ownerClass = item.ownerClass;
        record.callback   = item.callback;
        std::vector<Hidden> journal{record};
        auto                verify = [&] { return VerifyWindowAddress(item, snapshot, journal, probe); };
        check(verify() && VerifyWindowAddress(item, snapshot, {}, probe),
              L"ordinary icon omitted by COM is verified by window and ID with or without a prior journal");
        snapshot.registered = E_FAIL;
        check(!verify(), L"failed COM enumeration is not an omitted registration");
        snapshot.registered = S_OK;
        TrayGuid::Record conflict;
        conflict.owner      = item.owner;
        conflict.id         = item.id;
        conflict.guid.Data1 = 7;
        snapshot.records.push_back(conflict);
        check(!verify(), L"an unresolved or conflicting COM entry cannot become an ordinary address");
        snapshot.records.clear();
        journal[0].usesGuid = true;
        check(!verify(), L"a previous GUID is never silently replaced by a window address");
        journal[0] = record;
        journal[0].runtime.started++;
        check(!verify(), L"a stale owner lifetime cannot be reused for refolding");
        journal[0] = record;
        journal[0].callback++;
        check(!verify(), L"a changed callback prevents a stale journal match");
        journal[0]                = record;
        journal[0].originalHidden = true;
        check(!verify(), L"the fallback ignores a previously hidden icon");
        journal[0] = record;
        item.state |= TBSTATE_HIDDEN;
        check(!verify(), L"hidden toolbar rows do not gain new recovery ownership");
        item         = light[7];
        item.command = light[8].command;
        check(!verify(), L"an Explorer command now owned by another icon is rejected");
        item         = light[7];
        probe.lookup = [](HWND, UINT, const GUID&) -> HRESULT { return E_FAIL; };
        check(!verify(), L"no refold when both COM and direct Shell lookup fail");
        auto target = ReadClickTarget(light[7], {});
        check(target.size() == 1 && SameRuntime(light[7], target.front()) && target.front().version == 4,
              L"direct command lookup verifies the original icon and reads its current protocol");
        ToolbarReader reader(toolbar);
        check(reader.LoadImage(light[7]) && !light[6].image, L"only the requested panel image is copied");
        records[7].callback++;
        check(!reader.LoadImage(light[7]) && ReadClickTarget(light[7], {}).empty(),
              L"reassigned callback is rejected by both panel loading and direct click");
        records[7].callback--;
        auto stale    = light[7];
        stale.command = light[8].command;
        check(!reader.LoadImage(stale) && ReadClickTarget(stale, {}).empty(), L"reused command cannot select a different icon");
        auto selected = ScanTestToolbar(toolbar, false, &light[7]);
        check(selected.size() == 1 && SameRuntime(light[7], selected.front()) && selected.front().tip.empty(),
              L"click scan reads just the selected runtime and skips labels");
    }
    light.clear();
    full.clear();
    LARGE_INTEGER frequency, start, end;
    QueryPerformanceFrequency(&frequency);
    auto measure = [&](bool images) {
        QueryPerformanceCounter(&start);
        for (int n = 0; n < 20; n++) {
            auto list = scan(images);
            list.clear();
        }
        QueryPerformanceCounter(&end);
        return (end.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart;
    };
    DWORD  before = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    double fullMs = measure(true), lightMs = measure(false);
    check(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) == before, L"repeated metadata and image scans release their icon handles");
    wchar_t timing[200];
    swprintf_s(timing, L"BENCH 20 scans x 24 icons: with images=%.3f ms; metadata=%.3f ms\n", fullMs, lightMs);
    report += timing;
    testingOwnIcons = false;
    DestroyWindow(toolbar);
}
template <class Check> static void CheckRecoveryJournal(Check check) {
    TraySession session;
    session.recovery.path = app.tray.root + L"\\durable-recovery.ini";
    session.recovery.records.clear();
    Hidden record;
    record.runtime           = {GetCurrentProcessId(), ProcessStart(GetCurrentProcess()), app.window, 62100};
    record.usesGuid          = SUCCEEDED(CoCreateGuid(&record.guid));
    session.recovery.records = {record};
    bool wrote               = session.WriteRecovery();
    session.recovery.records.clear();
    session.RestoreHidden();
    check(wrote && session.recovery.records.size() == 1 && !ReadText(session.recovery.path).empty(),
          L"disk ownership journal survives memory loss and an unenumerated live icon");
    session.RestoreHidden(TraySession::RestoreScope::Unassigned);
    session.FoldAssigned();
    check(session.recovery.records.size() == 1 && !ReadText(session.recovery.path).empty(), L"refresh preserves a pending disk recovery record");
    std::vector<Hidden> parsed;
    check(ReadRecoveryFile(session.recovery.path, parsed) && parsed.size() == 1 && !parsed[0].originalHidden,
          L"readable recovery YAML retains the original visibility state");
    check(parsed.size() == 1 && parsed[0].usesGuid && IsEqualGUID(parsed[0].guid, record.guid),
          L"real GUID survives recovery serialization and memory loss");
    std::wstring complete = ReadText(session.recovery.path), broken = complete;
    auto older = complete;
    older.replace(older.find(L"Version=3"), 9, L"Version=2");
    WriteText(session.recovery.path, older);
    session.RestoreHidden();
    check(!session.recovery.healthy && ReadText(session.recovery.path) == older, L"unsupported journal remains untouched and blocks folding");
    size_t       guidAt = broken.find(L"Guid=");
    if (guidAt != std::wstring::npos) {
        size_t end = broken.find(L'\n', guidAt);
        broken.erase(guidAt, end == std::wstring::npos ? broken.size() - guidAt : end - guidAt + 1);
    }
    WriteText(session.recovery.path, broken);
    parsed.clear();
    check(!ReadRecoveryFile(session.recovery.path, parsed),
          L"version 3 journal missing GUID field is rejected rather than treated as window-addressed");
    WriteText(session.recovery.path, complete + L"\n[Icon2]\nIconId=7\n");
    parsed = {record};
    check(!ReadRecoveryFile(session.recovery.path, parsed) && parsed.size() == 1 && parsed.front().runtime == record.runtime,
          L"an incomplete second icon rolls back the entire import and keeps the caller's previous records");
    WriteText(session.recovery.path, complete + L"IconId=7\n");
    check(!ReadRecoveryFile(session.recovery.path, parsed) && parsed.size() == 1, L"duplicate fields cannot overwrite a verified recovery identity");
    WriteText(session.recovery.path, complete + L"; valid comment\r\n# another comment\r\nProcessStarted");
    check(!ReadRecoveryFile(session.recovery.path, parsed) && parsed.size() == 1 && parsed.front().runtime == record.runtime,
          L"a truncated final line without a newline invalidates the import");
    WriteText(session.recovery.path, complete);
    session.recovery.records.clear();
    DeleteFileW(session.recovery.path.c_str());
    std::wstring corrupt = L"[Recovery]\nVersion=3\n[Icon1]\nIconId=62100\n";
    TraySession  other;
    other.recovery.path    = app.tray.root + L"\\other-recovery.ini";
    other.recovery.records = {record};
    check(other.WriteRecovery(), L"second session keeps a separate recovery journal");
    WriteText(session.recovery.path, corrupt);
    session.RestoreHidden();
    check(!session.recovery.healthy && ReadText(session.recovery.path) == corrupt,
          L"invalid ownership journals are preserved rather than overwritten");
    DeleteFileW(session.recovery.path.c_str());
    check(other.recovery.healthy && other.lastError.empty() && !session.lastError.empty() && other.recovery.records.size() == 1 &&
              ReadText(other.recovery.path) == complete,
          L"a corrupt journal cannot pause, erase or overwrite another tray session");
    DeleteFileW(other.recovery.path.c_str());
    std::wstring old = std::to_wstring((ULONG_PTR)app.window) + L"\t" + std::to_wstring(record.runtime.id) + L"\t" + std::to_wstring(record.runtime.pid) + L"\t" +
                       std::to_wstring(record.runtime.started) + L"\n";
    WriteText(session.recovery.path, old);
    parsed.clear();
    check(!ReadRecoveryFile(session.recovery.path, parsed) && parsed.empty() && ReadText(session.recovery.path) == old,
          L"TSV is not accepted as a current recovery journal");
    // 同一 HWND 的 Explorer 零扩展值和本机符号扩展值必须匹配，其他编号仍须区分。
    RemoteTrayData remote{};
    remote.owner = 0x80db119eULL;
    auto native  = (HWND)(ULONG_PTR)0xffffffff80db119eULL;
    WriteText(session.recovery.path, L"[Recovery]\nVersion=3\n[Icon1]\nPath=\nClass=\nProcessId=83\nProcessStarted=100\nOwnerWindow=" +
              std::to_wstring(remote.owner) + L"\nIconId=42\nCallback=0\nWasHidden=0\nGuid=\n");
    parsed.clear();
    check(remote.Owner() == native && ReadRecoveryFile(session.recovery.path, parsed) && parsed.size() == 1 &&
              parsed[0].runtime == RuntimeIdentity{83, 100, native, 42} && !(parsed[0].runtime == RuntimeIdentity{83, 100, native, 43}) &&
              TrayOwner(0x80db119fULL) != native,
          L"Explorer and recovery match a sign-extended HWND while preserving icon and window identity");
    DeleteFileW(session.recovery.path.c_str());
    session.recovery.records.clear();
}
template <class Check> static void CheckRuleRefinement(Check check) {
    TraySession session;
    session.profilePath = app.tray.root + L"\\auto-keys.yml";
    TrayItem first;
    first.path         = ExePath();
    first.owner        = app.window;
    first.id           = 7;
    first.ownerClass   = L"Primary";
    first.addressKnown = true;
    first.runtime      = {GetCurrentProcessId(), ProcessStart(GetCurrentProcess()), app.window, first.id};
    auto second        = first;
    second.id = second.runtime.id = 8;
    second.ownerClass             = L"Secondary";
    auto third                    = first;
    third.id = third.runtime.id = 9;
    std::vector<TrayItem> previous{first};
    auto                  shortKey             = TrayIdentity::IconIndex(previous, L"path-guid").Unique(0);
    session.rules.config.assignments[shortKey] = L"Tools";
    session.rules.config.Save(session.profilePath);
    session.rules.ResolveGroups(previous);
    std::vector<TrayItem> current{second, first};
    session.ResolveAndRefine(previous, current);
    check(current[0].group.empty() && current[1].group == L"Tools" && current[1].key == IconKey(first, L"path-class"),
          L"adding a second icon refines the original path without grouping the newcomer");
    previous = current;
    current.push_back(third);
    session.ResolveAndRefine(previous, current);
    session.rules.bindings = {};
    session.rules.config.Load(session.profilePath);
    session.rules.ResolveGroups(current);
    check(session.rules.config.assignments.size() == 1 && current[0].group.empty() && current[1].group == L"Tools" &&
              current[1].key == IconKey(first, L"path-class-id") && current[2].group.empty(),
          L"same-class collision adds the number and survives reload without widening the rule");
}
template <class Check> static void CheckSettingsCommit(Check check) {
    using Result = SettingsDraft::Result;
    WallpaperTest::Backend backend;
    auto                   ini    = app.tray.root + L"\\draft.yml";
    auto                   before = CaptureTimer::api.preferences();
    TrayIdentity::Grouping live;
    SettingsDraft          session{live, before};
    session.plugins = app.plugins.Enabled();
    auto&                  next = session.capture;
    WriteText(ini, L"custom:\n  extra: keep\n");
    auto         original = ReadText(ini);
    std::wstring error;
    auto         apply                                   = [&] { return session.Apply(live, true, ini, app.tray.root, error); };
    session.draft.config.programAssignments[L"demo.exe"] = L"工具";
    session.wallpaper.position                           = DWPOS_FIT;
    auto deadline                                        = CaptureTimer::nextTime;
    next.intervalMinutes                                 = 0;
    check(apply() == Result::InvalidCapture && !WallpaperTest::reads && ReadText(ini) == original,
          L"invalid capture settings reject a combined save before touching Windows or the file");
    next.intervalMinutes    = 17;
    WallpaperTest::snapshot = WallpaperTest::Fixture(L"original.bmp");
    HANDLE file             = CreateFileW(ini.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(file != INVALID_HANDLE_VALUE && apply() == Result::SaveFailed && ReadText(ini) == original && live.config.programAssignments.empty() &&
              CaptureTimer::nextTime == deadline && CaptureTimer::api.preferences().intervalMinutes == before.intervalMinutes &&
              session.wallpaper.Edited() && WallpaperTest::snapshot.position == DWPOS_FILL,
          L"blocked combined commit rolls back wallpaper, retains edits and leaves active rules and timer alone");
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    check(apply() == Result::RefreshTray && !session.wallpaper.Edited() && live.config.programAssignments.count(L"demo.exe") &&
              CaptureTimer::api.preferences().intervalMinutes == 17 && WallpaperTest::snapshot.position == DWPOS_FIT &&
              ReadText(ini).find(L"extra: keep") != std::wstring::npos,
          L"retry publishes all three drafts together and preserves unrelated sections");
    WallpaperTest::Reset();
    next = before;
    check(apply() == Result::Applied && !WallpaperTest::reads && CaptureTimer::api.preferences().intervalMinutes == before.intervalMinutes,
          L"capture-only edit skips wallpaper service and tray refresh");
    auto external = ReadText(ini);
    Config::Transaction externalEdit(ini);
    externalEdit.root[L"plugins"][L"capture"].Set(L"interval_minutes", L"44");
    next.intervalMinutes = 45;
    check(externalEdit.Save() && apply() == Result::SaveFailed && ReadText(ini).find(L"interval_minutes: 44") != std::wstring::npos,
          L"a settings draft cannot overwrite external edits to the same plugin");
    WriteText(ini, external + L"\n# 手动注释\n");
    Config::Transaction unrelated(ini);
    unrelated.root[L"plugins"][L"resources"].FlagTo(L"enabled", false);
    check(unrelated.Save() && apply() == Result::Applied && ReadText(ini).find(L"# 手动注释") != std::wstring::npos &&
              ReadText(ini).find(L"enabled: false") != std::wstring::npos, L"unrelated plugin edits and comments survive capture Apply");
    next = before;
    check(apply() == Result::Applied, L"second Apply uses the last committed baseline");
    auto& wall     = session.wallpaper;
    auto  monitors = WallpaperTest::snapshot.monitors;
    wall.Refresh(monitors);
    wall.rows[0].edit = L"";
    std::swap(monitors[0], monitors[1]);
    check(wall.Refresh(monitors) && wall.rows[1].Image().empty() && apply() == Result::SaveFailed && wall.Edited() && WallpaperTest::writes.empty(),
          L"blank wallpaper input follows the same display across reordering and fails validation without writes");
    monitors[1].identity += L"-replacement";
    check(!wall.Refresh(monitors) && !wall.Edited() && wall.rows[1].Image() == monitors[1].image,
          L"a new display on the same connector does not inherit the old draft");
}

template <class Check> static void CheckPlugins(Check check) {
    auto toggle = [](PluginId id) { app.HandleTrayCommand(ToggleId(id)); };
    auto legacy = app.plugins.Enabled();
    check(legacy.Has(PluginId::Groups) && legacy.Has(PluginId::Capture) && !legacy.Has(PluginId::Sshfs),
          L"legacy profiles keep original features and leave unconfigured SSHFS off");
    auto config = ReadText(app.tray.profilePath);
    auto sample = config + L"\n# custom entry\nfuture: keep\n";
    WriteText(app.tray.profilePath, sample);
    auto original = CaptureTimer::api.preferences();
    toggle(PluginId::Capture);
    app.HandleTrayCommand(IDC_CAPTURE_NOW);
    app.OpenTrayPanel();
    check(!CaptureTimer::mainWindow && !CaptureTimer::IsBusy() && app.panel.window && !GetDlgItem(app.panel.window, IDC_CAPTURE_NOW) &&
              !app.plugins.Enabled().Has(PluginId::Capture), L"disabled capture stops its timer, commands and panel controls");
    app.panel.Close();
    app.ShowSettings();
    check(app.sheet.pages[GroupsPage] && !app.sheet.pages[CapturePage] && app.sheet.pages[MonitorsPage] &&
              !GetDlgItem(app.sheet.pages[AppearancePage], IDC_PANEL_CAPTURE),
          L"settings omit disabled capture");
    const auto fold = app.tray.rules.config.foldIcons;
    toggle(PluginId::Groups);
    toggle(PluginId::Resources);
    toggle(PluginId::Wallpaper);
    toggle(PluginId::Update);
    app.ShowGroups();
    auto menu = CreateRootMenu(app);
    check(app.sheet.window && !app.panel.window && TabCtrl_GetItemCount(PropSheet_GetTabControl(app.sheet.window)) == 1 &&
              app.sheet.pages[AboutPage] && !IsWindowVisible(GetDlgItem(app.sheet.pages[AboutPage], IDC_CHECK_UPDATE)) &&
              GetMenuState(menu, IDC_RESTORE_ALL, MF_BYCOMMAND) == (UINT)-1 &&
              GetMenuState(menu, ExitCommand, MF_BYCOMMAND) != (UINT)-1 && app.tray.icons.empty(),
          L"all plugins off leaves a functional host and About page");
    DestroyMenu(menu);
    toggle(PluginId::Capture);
    app.HandleTrayCommand(IDC_CAPTURE_SETTINGS);
    auto capture = app.sheet.pages[CapturePage];
    check(capture && !app.sheet.pages[GroupsPage] && PropSheet_GetCurrentPageHwnd(app.sheet.window) == capture &&
              CaptureTimer::mainWindow == app.window, L"standalone capture restarts and maps its settings to the first tab");
    auto format = GetDlgItem(capture, IDC_CAPTURE_FORMAT);
    SendMessageW(format, CB_SETCURSEL, 1, 0);
    SendMessageW(capture, WM_COMMAND, MAKEWPARAM(IDC_CAPTURE_FORMAT, CBN_SELCHANGE), (LPARAM)format);
    check(app.sheet.HasChanges(), L"format selection enables Apply independently");
    SetWindowTextW(format, L"yyyyMMdd_HH-mm-ss");
    SetDlgItemInt(capture, IDC_CAPTURE_INTERVAL, 23, FALSE);
    bool applied = PropSheet_Apply(app.sheet.window);
    auto saved = ReadText(app.tray.profilePath);
    check(applied && CaptureTimer::api.preferences().format == L"yyyyMMdd_HH-mm-ss" && saved.find(L"yyyyMMdd_HH-mm-ss") != saved.npos,
          L"custom format overrides the preset and survives Apply");
    Config::Node switches;
    check(Config::Parse(saved,switches) && applied && CaptureTimer::api.preferences().intervalMinutes == 23 && app.tray.rules.config.foldIcons == fold &&
              switches.Plugin(L"groups").At(L"icons").Get(L"path|fixture") == L"工具" && switches.Plugin(L"wallpaper").At(L"monitors").Get(L"test") == L"chosen.jpg" &&
              saved.find(L"# custom entry") != saved.npos && saved.find(L"future: keep") != saved.npos &&
              switches.Plugin(L"capture").Flag(L"enabled") && !switches.Plugin(L"groups").Flag(L"enabled",true) && !switches.Plugin(L"resources").Flag(L"enabled",true) &&
              !switches.Plugin(L"wallpaper").Flag(L"enabled",true) && !switches.Plugin(L"update").Flag(L"enabled",true), L"capture-only Apply preserves groups, wallpaper and other plugins on disk");
    if (app.sheet.window)
        DestroyWindow(app.sheet.window);
    WriteText(app.tray.profilePath, config);
    app.LoadSettings(true);
    check(app.plugins.Enabled() == legacy && CaptureTimer::api.preferences().intervalMinutes != 23 &&
              CaptureTimer::api.preferences().directory == original.directory, L"external reload restores the legacy set and timer settings");
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    app.tray.root = ExePath();
    app.tray.root.resize(app.tray.root.find_last_of(L'\\'));
    app.tray.root += L"\\capture-integration";
    CaptureTimer::MakeDirectories(app.tray.root);
    app.tray.profilePath           = app.tray.root + L"\\groups.yml";
    app.tray.recovery.path = app.tray.root + L"\\restore-icons.ini";
    AppPaths::EnsureData(app.tray.root);
    DebugLog::Initialize(AppPaths::Data(app.tray.root));
    DebugLog::enabled = true;
    std::wstring report;
    bool         ok    = true;
    auto         check = [&](bool value, const wchar_t* description) {
        report += (value ? L"PASS " : L"FAIL ") + std::wstring(description) + L"\n";
        ok &= value;
    };
    WNDCLASSW wc     = {};
    wc.hInstance     = instance;
    wc.lpfnWndProc   = Receiver;
    wc.lpszClassName = L"Crli.Capture.IntegrationTest";
    RegisterClassW(&wc);
    app.window   = CreateWindowW(wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    CheckTrayScanning(check, report);
    CheckRuleRefinement(check);
    CheckRecoveryJournal(check);
    std::wstring originalConfig = app.tray.profilePath;
    app.tray.profilePath                     = app.tray.root + L"\\..\\..\\..\\defaults\\groups.yml";
    app.LoadSettings();
    check(app.tray.rules.config.debugLogging && DebugLog::enabled.load() && TrayConfig::Settings{}.debugLogging,
          L"both a new profile and the shipped YAML enable debug logging by default");
    check(!ReadText(app.tray.profilePath).empty() && app.tray.rules.config.assignments.empty() && app.tray.rules.config.pathAssignments.empty() &&
              app.tray.rules.config.programAssignments.empty() && app.tray.rules.config.iconMatch == L"path-guid" && app.tray.rules.config.foldIcons,
          L"shipped YAML loads portable defaults without personal grouping rules");
    app.tray.profilePath = originalConfig;
    check(NativeResources::ThreadCount() > 0, L"shared resource sampler reports this process's threads");
    const std::wstring config = L"host:\n  debug_logging: true\nplugins:\n  groups:\n    icons:\n      'path|fixture': 工具\n"
                                L"  capture:\n    output_directory: C:\\测试\n    file_name_format: HH-mm-ss\n    interval_minutes: 30\n"
                                L"  wallpaper:\n    by_resolution:\n      640x480: resources\\default.jpg\n    position: 3\n    monitors:\n      test: chosen.jpg\n";
    WriteText(app.tray.profilePath, config);
    WriteText(app.tray.root + L"\\config.json", L"obsolete");
    app.plugins.Configure(app, app.LoadSettings().value(), false);
    CaptureTimer::testCapture = FakeCapture;
    if (DesktopState::Current().locked) {
        app.HandleTrayCommand(IDC_CAPTURE_NOW);
        check(CaptureTimer::locked && !CaptureTimer::IsBusy() && !CaptureTimer::DesktopAvailable() && !captures,
              L"starting in a locked session blocks manual capture before the first session notification");
    }
    CaptureTimer::OnSessionChange(WTS_SESSION_UNLOCK);
    KillTimer(app.window, CaptureTimer::IntegratedTimer);
    auto prefs = CaptureTimer::api.preferences();
    check(prefs.intervalMinutes == 30 && prefs.directory == L"C:\\测试" && prefs.format == L"HH-mm-ss" && ReadText(app.tray.profilePath) == config &&
              ReadText(app.tray.root + L"\\config.json") == L"obsolete", L"startup reads the unified YAML without modifying files");
    app.LoadSettings();
    bool saved = app.tray.rules.config.Save(app.tray.profilePath);
    Config::Node merged;
    saved &= Config::Read(app.tray.profilePath,merged);
    check(app.tray.rules.config.assignments[L"path|fixture"] == L"工具" && saved && merged.Plugin(L"capture").Get(L"interval_minutes") == L"30" &&
              merged.Plugin(L"wallpaper").Get(L"position") == L"3" && merged.Plugin(L"wallpaper").At(L"monitors").Get(L"test") == L"chosen.jpg" &&
              merged.Plugin(L"wallpaper").At(L"by_resolution").Get(L"640x480") == L"resources\\default.jpg", L"saving groups preserves current capture and wallpaper sections");
    SetCurrentDirectoryW(app.tray.root.c_str());
    CaptureTimer::settings.directory = app.tray.root + L"\\Captures";
    auto draft                       = CaptureTimer::api.preferences();
    draft.intervalMinutes            = 15;
    std::wstring             error;
    Config::Transaction update(app.tray.profilePath);
    check(CaptureTimer::api.stage(draft, update.root[L"plugins"][L"capture"], error) && CaptureTimer::settings.intervalMinutes == 30 && update.Save(error),
          L"staging the capture draft does not change the running timer");
    app.LoadSettings(true);
    check(CaptureTimer::settings.intervalMinutes == 15 && CaptureTimer::FromTicks(CaptureTimer::nextTime).wMinute % 15 == 0,
          L"reload reads the saved interval and aligns the next capture");
    check(ReadText(app.tray.profilePath).find(L"path|fixture': 工具") != std::wstring::npos && ReadText(app.tray.profilePath).find(L"test: chosen.jpg") != std::wstring::npos,
          L"saving capture settings preserves the other sections");
    CheckSettingsCommit(check);
    auto due = CaptureTimer::nextTime;
    check(CaptureTimer::DelayUntil(due - 6000000000ULL, due) == 600000 && CaptureTimer::DelayUntil(due - 10001, due) == 2,
          L"scheduler uses an aligned delay and rounds fractional milliseconds up");
    CaptureTimer::OnTimer(due - 1);
    CaptureTimer::OnTimer(due);
    check(WaitForCompletion() && captures == 1, L"early timer waits and the boundary fires once");
    CaptureTimer::OnTimer(due);
    CaptureTimer::OnTimer(CaptureTimer::nextTime + 120000000ULL);
    CaptureTimer::OnSessionChange(WTS_SESSION_LOCK);
    CaptureTimer::OnTimer(CaptureTimer::nextTime);
    CaptureTimer::OnSessionChange(WTS_SESSION_UNLOCK);
    app.HandleTrayCommand(PauseCommand);
    CaptureTimer::OnTimer(CaptureTimer::nextTime);
    app.HandleTrayCommand(PauseCommand);
    check(WaitForCompletion() && captures == 1 && CaptureTimer::nextTime > CaptureTimer::Now(),
          L"duplicate, late, locked and paused timers do not take a second screenshot");
    check(app.plugins.TrayActive(), L"legacy configuration loads the T DLL");
    app.Handle(app.window, TrayCallback, 1, WM_LBUTTONUP);
    app.Handle(app.window, TrayCallback, 0, MAKELPARAM(WM_LBUTTONUP, 1));
    app.Handle(app.window, TrayCallback, 0, MAKELPARAM(NIN_SELECT, 1));
    MSG activation{};
    check(PeekMessageW(&activation, app.window, TrayActionMessage, TrayActionMessage, PM_REMOVE) && activation.wParam == 1 &&
              !PeekMessageW(&activation, app.window, TrayActionMessage, TrayActionMessage, PM_REMOVE), L"only v4 selection opens T and opens it once");
    for (bool right : {false, true}) {
        app.Handle(app.window, TrayCallback, 0, MAKELPARAM(right ? WM_CONTEXTMENU : NIN_SELECT, 1));
        MSG  click = {};
        bool found = PeekMessageW(&click, app.window, WM_APP + 8, WM_APP + 8, PM_REMOVE) != 0;
        check(found && click.wParam == (right ? 2u : 1u),
              right ? L"right click survives loss of tray registration cache" : L"left click survives loss of tray registration cache");
    }
    app.HandleTrayCommand(IDC_CAPTURE_NOW);
    check(WaitForCompletion() && CaptureTimer::api.status(false).find(L"已保存") != std::wstring::npos,
          L"successful worker updates visible status through host message loop");
    check(workerPriority == THREAD_PRIORITY_BELOW_NORMAL && GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_NORMAL,
          L"capture yields CPU priority while tray UI keeps normal priority");
    outcome = false;
    app.HandleTrayCommand(IDC_CAPTURE_NOW);
    check(WaitForCompletion() && CaptureTimer::api.status(false).find(L"失败") != std::wstring::npos,
          L"failed worker clears busy state and shows failure");
    wc.lpfnWndProc   = PopupProc;
    wc.lpszClassName = PopupClass;
    RegisterClassW(&wc);
    app.OpenTrayPanel();
    check(GetDlgItem(app.panel.window, CaptureStatusControl) && GetDlgItem(app.panel.window, IDC_CAPTURE_SETTINGS) &&
              GetDlgItem(app.panel.window, IDC_RESTORE_ALL),
          L"T panel has screenshot controls and a restore-all button");
    outcome    = true;
    HWND popup = app.panel.window;
    SendMessageW(popup, WM_COMMAND, IDC_CAPTURE_NOW, 0);
    MSG  command = {};
    bool posted  = PeekMessageW(&command, app.window, WM_COMMAND, WM_COMMAND, PM_REMOVE) != 0;
    if (posted)
        DispatchMessageW(&command);
    check(posted && command.wParam == IDC_CAPTURE_NOW && WaitForCompletion(), L"T immediate-capture button dispatches to worker");
    DebugLog::Write(L"INTEGRATION log marker");
    check(ReadText(DebugLog::path).find(L"COMPLETE received success=1") != std::wstring::npos, L"local log records capture completion");
    WriteText(DebugLog::path, std::wstring(1024 * 1024, L'x'));
    DebugLog::Write(L"ROTATED marker");
    check(GetFileAttributesW((DebugLog::path + L".1").c_str()) != INVALID_FILE_ATTRIBUTES &&
              ReadText(DebugLog::path).find(L"ROTATED marker") != std::wstring::npos,
          L"debug log rotates at one MiB");
    CheckPlugins(check);
    app.plugins.Shutdown();
    DestroyWindow(app.window);
    app.window = nullptr;
    WriteText(app.tray.root + L"\\report.txt", report);
    return ok ? 0 : 1;
}
