#include "../common/Win32.h"
#include <windowsx.h>
#include <wtsapi32.h>
#include <map>
#include <set>
#include "../common/NativeResources.h"
#include "../common/TraySupport.h"
#include "../config/TrayConfig.h"
#include "../config/PortableIni.h"
#include "../tray/TrayIdentity.h"
#include "../tray/TrayGuid.h"
#include "../tray/TrayPanel.h"
#include "AppLifecycle.h"
#include "TrayCli.h"

using namespace TraySupport;
using namespace TrayIdentity;
using TrayPanel::CallbackSequence;
using TrayPanel::FriendlyIconName;
#include "../common/DebugLog.h"
#include "../common/AppPaths.h"
#include "AppVersion.h"
#include "../update/UpdateHost.h"
#include "../ui/TraySettingsIds.h"
#include "../capture/CaptureTimer.h"
#ifdef NATIVE_TEST_BUILD
// Isolated tests can inject a fake encoder; production links a separate module.
#include "../capture/ScreenCaptureTimer.cpp"
#endif
// 持久设置、运行时匹配及退出状态分别归属自己的对象。
static TrayConfig::Settings settingsConfig;
static TrayIdentity::MatchState matchState;
static TrayIdentity::Matcher matcher(settingsConfig, matchState);
static AppLifecycle lifecycle;
static constexpr auto AppClass = Update::HostClass, PopupClass = L"Crli.TrayGroups.Popup";
static constexpr UINT TrayCallback = WM_APP + 1, StopApp = WM_APP + 3, RefreshApp = WM_APP + 4, RestoreAllApp = WM_APP + 5;
static const int ResourceTimer = 2, RefreshTimer = 3, SingleTimer = 4, ReFoldTimer = 5, RestoreTimer = 6;
static constexpr int ReFoldChecks = 6;
static HWND mainWindow, popupWindow, settingsWindow, resourceWindow;
static HWND listWindow, groupEdit, foldCheck, resourceText, scopeEdit, matchEdit;
static NativeHandles::Icon appIcon;
static std::vector<std::wstring> popupGroups;
static HIMAGELIST settingsImages = nullptr;
static bool groupEditing = false, fillingSettings = false;
static HFONT appFont = nullptr;
static std::wstring baseDir, configPath, recoveryPath;
static bool refreshing = false;
static UINT taskbarCreated;
static int pendingClick = -1, reFoldAttempts = 0;
static constexpr UINT TrayIconId = 1;
static bool trayRegistered = false;
static unsigned forwardingFailures = 0;
static std::wstring latestError;
#ifdef NATIVE_TEST_BUILD
static bool testingOwnIcons = false;
#endif
static std::vector<TrayItem> items, settingsItems;
static std::vector<Hidden> hidden;
static void LogError(const std::wstring &s) {
    latestError = s;
    DebugLog::Write(L"ERROR " + s);
    OutputDebugStringW((L"TrayGroups: " + s + L"\n").c_str());
}
// 主程序仅负责将配置变化同步到日志及窗口，不承担 INI 解析。
static std::wstring LoadSettings(bool reloadCapture = false) {
    std::wstring text;
    if (!PortableIni::Read(configPath, text)) { LogError(L"无法读取 groups.ini，保留当前设置"); return {}; }
    settingsConfig.Parse(text);
    if (reloadCapture) CaptureTimer::ReloadPreferences(text);
    DebugLog::enabled = settingsConfig.debugLogging;
    return text;
}
static bool SaveSettings() { settingsConfig.debugLogging = DebugLog::enabled.load(); return settingsConfig.Save(configPath); }
static void RememberSettingsPosition(HWND h) {
    if (IsIconic(h)) return;
    RECT r;
    if (GetWindowRect(h, &r) && !settingsConfig.SaveWindowPosition(configPath, r.left, r.top)) LogError(L"无法保存设置窗口位置");
}

static std::wstring ClassOf(HWND w) { wchar_t c[128] = {}; GetClassNameW(w, c, 128); return c; }

static std::wstring OwnerClass(HWND owner, DWORD pid) {
    std::wstring cls = ClassOf(owner); if (Lower(cls).find(L"atl:") != 0) return cls;
    auto address = wcstoull(cls.c_str() + 4, nullptr, 16);
    NativeHandles::Handle process(OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid));
    wchar_t file[32768];
    auto size = process ? GetMappedFileNameW(process, (void *)address, file, std::size(file)) : 0;
    if (size) return L"atl@" + FileName(std::wstring(file, size));
    return L"atl";
}
static bool Send(HWND h, UINT msg, WPARAM w, LPARAM l, DWORD_PTR &result) {
    return SendMessageTimeoutW(h, msg, w, l, SMTO_ABORTIFHUNG | SMTO_BLOCK, 300, &result) != 0;
}
template <class T> static bool ReadMemory(HANDLE p, ULONG_PTR a, T &v) {
    SIZE_T n = 0; return ReadProcessMemory(p, (void *)a, &v, sizeof(v), &n) && n == sizeof(v);
}
struct RemoteTrayData {
    uint64_t owner;
    uint32_t id, callback, reserved, version;
    uint64_t icon;
    HWND Owner() const { return TrayOwner(owner); }
};
static_assert(sizeof(RemoteTrayData) == 32, "Unexpected Explorer tray layout");
static void FreeItems(std::vector<TrayItem> &list) { list.clear(); }
static bool RecoveryMatches(const Hidden &record, const TrayItem &item);
static void ResolveTrayGuids(std::vector<TrayItem> &list);
#include "../tray/TrayEnumeration.h"
#include "../tray/TrayVisibility.h"
#include "../tray/TrayRecovery.h"
#include "../tray/TrayFolding.h"
static HICON MakeAppIcon() {
    HICON embedded = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0);
    // 正式版与测试版都嵌入 T 图标。资源不可用时复制系统图标，保持句柄独立所有权。
    return embedded ? embedded : CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
}
static void DeleteNotifications() {
    if (!trayRegistered) return;
    NOTIFYICONDATAW n = {sizeof(n), mainWindow, TrayIconId}; Shell_NotifyIconW(NIM_DELETE, &n);
    trayRegistered = false;
}
static void SyncNotifications() {
    if (trayRegistered) return;
    if (!appIcon) appIcon = MakeAppIcon();
    NOTIFYICONDATAW n{sizeof(n), mainWindow, TrayIconId, NIF_MESSAGE | NIF_ICON | NIF_TIP, TrayCallback, appIcon};
    wcscpy_s(n.szTip, L"TrayGroups " TRAYGROUPS_VERSION_W L" · 左键分组和截图，右键菜单");
    BOOL registered = Shell_NotifyIconW(NIM_ADD, &n);
    if (!registered) {
        DWORD error = GetLastError();
        registered = Shell_NotifyIconW(NIM_MODIFY, &n);
        DebugLog::Write(L"TRAY add failed win32=" + Number(error) + L" modify-existing=" + Number(registered));
    }
    if (registered) {
        n.uVersion = NOTIFYICON_VERSION_4;
        BOOL versioned = Shell_NotifyIconW(NIM_SETVERSION, &n);
        DebugLog::Write(L"TRAY registered id=" + Number(TrayIconId) + L" version4=" + Number(versioned));
        trayRegistered = true;
    } else {
        LogError(L"添加 T 图标失败，Win32=" + Number(GetLastError()));
    }
}

static void RefineConflicts(const std::vector<TrayItem> &previous, std::vector<TrayItem> &current) {
    if (settingsConfig.iconMatch != L"path-guid" || matchState.pendingRules.empty()) return;
    bool changed = false;
    for (const auto &icon : current) {
        if (!icon.pending || !icon.addressKnown || !matchState.pendingRules.count(icon.key) ||
            (icon.key.find(L"path|") != 0 && icon.key.find(L"path-class|") != 0))
            continue;
        auto bound = matchState.ruleBindings.find(icon.key);
        if (bound == matchState.ruleBindings.end() || !(bound->second == icon.runtime)) continue;
        // 只升级上一轮仍能识别的原图标。冷启动时已出现冲突则等待用户选择。
        if (std::none_of(previous.begin(), previous.end(),
                         [&](const TrayItem &old) { return old.key == icon.key && old.addressKnown && SameRuntime(old, icon); }))
            continue;
        auto key = TrayIdentity::AssignmentKey(icon, settingsConfig.iconMatch, current);
        if (key.empty() || key.find(L"path|") == 0 || key == icon.key || settingsConfig.assignments.count(key)) continue;
        auto group = settingsConfig.assignments.at(icon.key);
        if (!TrayConfig::RefineIconRule(configPath, icon.key, key, group)) {
            LogError(L"图标规则发生冲突，无法保存细分规则，请检查配置");
            continue;
        }
        matcher.ForgetRule(icon.key);
        settingsConfig.assignments[key] = group;
        changed = true;
    }
    if (changed) matcher.ResolveGroups(current);
}
static void Refresh(bool restore = false) {
    // 常驻刷新只扫描元数据。用户打开界面时再取图标副本，减少句柄和内存开销。
    if (refreshing) return;
    refreshing = true;
    if (restore) RestoreHidden();
    auto current = ReadTray(false); RefineConflicts(items, current);
    // 展开向上箭头时，Explorer 可能暂时查不到已隐藏的 GUID。保留上次同一图标的候选。
    TrayPanel::ResolveHints(current, settingsConfig, items, ExplorerProbe());
    items = std::move(current);
    SyncNotifications();
    if (RestoreUnassigned()) FoldAssigned(true);
    refreshing = false;
}
#include "../tray/TrayForwarding.h"
static void ClosePopup() { if (popupWindow) DestroyWindow(popupWindow); }
static void ShowSettings(int page = 0);
static void ShowResources();
static std::wstring ResourceReport() {
    auto actual = NativeResources::Read(); DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    unsigned threads = NativeResources::ThreadCount();
    wchar_t report[2304] = {};
    double cpu = actual.cpuSeconds;
    static double previousCpu = 0;
    static ULONGLONG previousWall = 0; ULONGLONG wall = GetTickCount64();
    SYSTEM_INFO sys; GetSystemInfo(&sys);
    double percent =
        previousWall && wall > previousWall ? (cpu - previousCpu) * 100000.0 / (wall - previousWall) / std::max(1ul, sys.dwNumberOfProcessors) : 0;
    previousCpu = cpu; previousWall = wall;
    swprintf_s(report,
               L"TrayGroups.exe · 原生 Win32\r\n\r\n任务管理器口径（专用工作集）：%.2f "
               L"MiB\r\n专用提交内存：%.2f MiB\r\n总工作集（含共享内存）：%.2f MiB\r\nCPU 当前：%.2f "
               L"%%    累计：%.2f 秒\r\n线程：%u（每 5 秒采样）    句柄：%lu\r\n分组数量：%u    "
               L"托盘项目：%llu\r\n已折叠原图标：%llu    转发失败：%u\r\n\r\n"
               L"最近截图采样峰值（专用工作集）：%.2f MiB\r\n不强制清空工作集。",
               actual.privateWorking / 1048576.0, actual.privateCommit / 1048576.0, actual.working / 1048576.0, percent, cpu, threads, handles,
               (unsigned)settingsConfig.GroupNames().size(), (unsigned long long)items.size(), (unsigned long long)hidden.size(),
               forwardingFailures, CaptureTimer::PeakPrivateWorkingSet() / 1048576.0);
    std::wstring result = report;
    if (!latestError.empty()) result += L"\r\n最近状态：" + latestError;
    return result;
}
#include "../ui/NativeTrayPanel.h"
static void CheckForUpdates() {
    HWND owner = settingsWindow ? settingsWindow : mainWindow;
    if (Update::Running()) {
        MessageBoxW(owner, L"更新窗口已打开，请完成当前检查。", L"TrayGroups", MB_ICONINFORMATION);
    } else if (lifecycle.CanFold() && !Update::Start(baseDir)) {
        MessageBoxW(owner, L"无法启动更新器，请检查程序目录的写入权限。", L"TrayGroups", MB_ICONWARNING);
    }
}
#include "../ui/TraySettings.h"
static LRESULT CALLBACK ResourceProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_TIMER) { SetWindowTextW(resourceText, ResourceReport().c_str()); return 0; }
    if (msg == WM_DESTROY) { KillTimer(h, ResourceTimer); resourceWindow = nullptr; return 0; }
    return DefWindowProcW(h, msg, w, l);
}
static void ShowResources() {
    if (resourceWindow) { SetForegroundWindow(resourceWindow); return; }
    resourceWindow =
        CreateWindowExW(WS_EX_APPWINDOW, L"Crli.TrayGroups.Resources", L"TrayGroups · 资源占用", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                        CW_USEDEFAULT, CW_USEDEFAULT, 540, 420, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    UiStyle::FitClient(resourceWindow, 540, 350);
    resourceText =
        UiStyle::Child(resourceWindow, L"STATIC", ResourceReport().c_str(), SS_NOPREFIX | WS_TABSTOP, UiStyle::Scale(resourceWindow, 18),
                       UiStyle::Scale(resourceWindow, 16), UiStyle::Scale(resourceWindow, 504), UiStyle::Scale(resourceWindow, 320), 0, appFont);
    SetTimer(resourceWindow, ResourceTimer, 1000, nullptr);
    ShowWindow(resourceWindow, SW_SHOW);
    SetForegroundWindow(resourceWindow);
}
static void ContinueRestoring() {
    // 恢复可重试，失败记录不能清空；退出还要同时等截图工作线程完成。
    RestoreHidden();
    bool pending = !recoveryHealthy || !hidden.empty();
    std::wstring status = pending ? L"仍有 " + Number(hidden.size()) + L" 个图标待恢复，记录已保留" : L"本程序隐藏的图标已全部恢复";
    if (!recoveryHealthy) status = L"恢复记录无法处理，文件已保留，请查看日志";
    DebugLog::Write(L"RESTORE status=" + status);
    if (settingsWindow) SetWindowTextW(settingsWindow, (L"TrayGroups 设置 · " + status).c_str());
    if (pending && recoveryHealthy && ++lifecycle.restoreAttempts < 10 && mainWindow) SetTimer(mainWindow, RestoreTimer, 200, nullptr);
    else {
        KillTimer(mainWindow, RestoreTimer);
        if (pending) LogError(status);
        if (lifecycle.IsStopping() && !pending && !CaptureTimer::IsBusy()) DestroyWindow(mainWindow);
    }
}
static void CancelRefold() {
    ClosePopup();
    CloseMenuOverflow();
    KillTimer(mainWindow, ReFoldTimer);
    reFoldAttempts = 0;
}
static void RestoreAllOwnedIcons() {
    CancelRefold();
    lifecycle.restoreAttempts = 0;
    settingsConfig.foldIcons = false;
    if (!TrayConfig::PauseFolding(configPath)) LogError(L"折叠已暂停，但暂停设置未能保存");
    ContinueRestoring();
    if (settingsWindow) { settingsDraft.foldIcons = false; SendMessageW(foldCheck, BM_SETCHECK, BST_UNCHECKED, 0); FillSettings(); }
}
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
    HMENU menu = CreatePopupMenu(); if (!menu) return nullptr;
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
    HMENU menu = CreateRootMenu(); if (!menu) return;
    auto point = PanelAnchor();
    SetForegroundWindow(mainWindow);
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, mainWindow, nullptr);
    DestroyMenu(menu);
    PostMessageW(mainWindow, WM_NULL, 0, 0);
    if (command) { DebugLog::Write(L"MENU command=" + Number(command)); PostMessageW(mainWindow, WM_COMMAND, command, 0); }
}
#ifdef NATIVE_TEST_BUILD
static void (*testOpenTrayText)(const std::wstring &) = nullptr;
#endif
static void OpenTrayText(HWND owner, const std::wstring &path) {
#ifdef NATIVE_TEST_BUILD
    if (testOpenTrayText) { testOpenTrayText(path); return; }
#endif
    if ((INT_PTR)ShellExecuteW(owner, L"open", L"notepad.exe", (L"\"" + path + L"\"").c_str(), baseDir.c_str(), SW_SHOWNORMAL) <= 32)
        LogError(L"无法打开文件：" + path);
}
static bool HandleTrayCommand(HWND owner, UINT command) {
    switch (command) {
    case SettingsCommand: ShowSettings(); return true;
    case ResourcesCommand:
    case CaptureTimer::ResourcesCommand: ShowResources(); return true;
    case WallpaperCommand: ShowSettings(4); return true;
    case CaptureTimer::SettingsCommand: ShowSettings(2); return true;
    case ReapplyWallpaperCommand: {
        std::wstring error;
        if (Wallpaper::Reapply(baseDir, error)) {
            WallpaperPage::Refresh(settingsPages[4]);
        } else {
            LogError(error);
            MessageBoxW(owner, error.c_str(), L"重新应用壁纸", MB_ICONWARNING);
        }
        return true;
    }
    case CheckUpdateCommand: CheckForUpdates(); return true;
    case ReloadCommand: PostMessageW(owner, RefreshApp, 0, 0); return true;
    case RestoreCommand:
    case IDC_RESTORE_ALL: RestoreAllOwnedIcons(); return true;
    case ExitCommand: PostMessageW(owner, StopApp, 0, 0); return true;
    case EditConfigCommand: OpenTrayText(owner, configPath); return true;
    case OpenLogCommand: OpenTrayText(owner, DebugLog::path); return true;
    case ToggleLogCommand: {
        bool previous = DebugLog::enabled.load();
        DebugLog::Write(L"DEBUG logging disabled");
        DebugLog::enabled = !previous;
        if (!SaveSettings()) {
            DebugLog::enabled = previous;
            settingsConfig.debugLogging = previous;
            MessageBoxW(owner, L"无法保存日志开关", L"TrayGroups", MB_ICONERROR);
        } else {
            DebugLog::Write(L"DEBUG logging enabled");
        }
        return true;
    }
    default: return CaptureTimer::HandleMenu(command);
    }
}
static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == TrayCallback) {
        bool legacy = HIWORD(l) == 0; UINT id = legacy ? (UINT)w : HIWORD(l), event = LOWORD(l);
        if (event != WM_MOUSEMOVE)
            DebugLog::Write(L"TRAY callback id=" + Number(id) + L" event=" + Number(event) + L" known=" +
                            Number(trayRegistered && id == TrayIconId));
        // Explorer 仍可能保留 T，不能因注册缓存丢失而禁用点击。
        if (id != TrayIconId) return 0;
        if (event == WM_CONTEXTMENU || (legacy && event == WM_RBUTTONUP)) PostMessageW(h, WM_APP + 8, 2, 0);
        else if (event == NIN_SELECT || event == NIN_KEYSELECT || (legacy && event == WM_LBUTTONUP)) PostMessageW(h, WM_APP + 8, 1, id);
        return 0;
    }
    if (msg == WM_APP + 8) {
        if (w == 2) RootMenu();
        else if (l == TrayIconId) popupWindow ? ClosePopup() : ShowGroups();
        return 0;
    }
    if (msg == WM_TIMER) {
        if (w == CaptureTimer::IntegratedTimer) CaptureTimer::OnTimer();
        else if (w == RestoreTimer) ContinueRestoring();
        else if (w == ReFoldTimer) CheckAfterClick(h);
        else if (w == RefreshTimer && !popupWindow && !settingsWindow) Refresh();
        return 0;
    }
    if (msg == Update::RequestExit) {
        // 下载期间可能又编辑了设置。安装前在 UI 线程做最后一次检查。
        if (!Update::Running() || w != Update::childId || !lifecycle.CanFold() ||
            (settingsWindow && IsWindowEnabled(GetDlgItem(settingsWindow, IDC_APPLY))))
            return 0;
        auto guard = recoveryGuard ? GetProcessId(recoveryGuard) : 0;
        if (!PostMessageW(h, StopApp, 0, 0)) return 0;
        return guard ? guard : Update::NoGuard;
    }
    switch (msg) {
    case StopApp:
        // 先停后台刷新，等恢复与截图完成后再销毁窗口。
        DebugLog::Write(L"STOP requested busy=" + Number(CaptureTimer::IsBusy()));
        lifecycle.BeginExit();
        CaptureTimer::PrepareStop();
        KillTimer(h, RefreshTimer);
        CancelRefold();
        ContinueRestoring(); return 0;
    case WM_CLOSE: PostMessageW(h, StopApp, 0, 0); return 0;
    case RestoreAllApp: RestoreAllOwnedIcons(); return 0;
    case RefreshApp:
        LoadSettings(true);
        Refresh(!settingsConfig.foldIcons);
        ReloadSettingsPage(); return 0;
    case WM_COMMAND:
        if (HandleTrayCommand(h, LOWORD(w))) return 0;
        break;
    case WM_POWERBROADCAST:
        if (w != PBT_APMRESUMEAUTOMATIC) break;
        [[fallthrough]];
    case WM_TIMECHANGE: CaptureTimer::Reschedule(); return TRUE;
    case WM_WTSSESSION_CHANGE: CaptureTimer::OnSessionChange(w); return 0;
    case WM_QUERYENDSESSION:
        if (CaptureTimer::IsBusy()) return FALSE;
        lifecycle.BeginExit();
        RestoreHidden();
        return recoveryHealthy && hidden.empty();
    case WM_ENDSESSION:
        if (!w) { lifecycle.CancelExit(); SetTimer(h, RefreshTimer, 30000, nullptr); }
        return 0;
    }
    if (msg == taskbarCreated) {
        trayRegistered = false;
        SetTimer(h, RefreshTimer, 30000, nullptr);
        RestoreHidden();
        Refresh(); return 0;
    }
    if (msg == WM_DESTROY) {
        lifecycle.BeginShutdown();
        KillTimer(h, RefreshTimer);
        CancelRefold();
        if (settingsWindow) DestroyWindow(settingsWindow);
        if (resourceWindow) DestroyWindow(resourceWindow);
        CaptureTimer::Shutdown();
        WTSUnRegisterSessionNotification(h);
        RestoreHidden();
        DeleteNotifications();
        FreeItems(items);
        PostQuitMessage(0); return 0;
    }
    if (msg == CaptureTimer::IntegratedDone) {
        CaptureTimer::OnCompletion(w != 0);
        if (popupWindow) SetDlgItemTextW(popupWindow, CaptureStatusControl, CaptureTimer::StatusText(true).c_str());
        if (lifecycle.IsStopping()) PostMessageW(h, StopApp, 0, 0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
#ifndef NATIVE_TEST_BUILD
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR cmd, int) {
    baseDir = ExePath();
    baseDir.resize(baseDir.find_last_of(L'\\'));
    configPath = PortableIni::Path(baseDir); recoveryPath = AppPaths::Data(baseDir) + L"\\restore-icons.ini";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring args = Trim(cmd ? cmd : L"");
    if (args.find(L"--recovery-watch ") == 0) return RunRecoveryWatch(args.substr(17));
    HWND existing = FindWindowW(AppClass, nullptr);
    if (args == L"--list" || args == L"--panel") {
        // 独立只读快照：不调用 Refresh，避免注册 T、折叠、恢复或写入配置。
        settingsConfig.Load(configPath);
        if ((GetFileAttributesW(AppPaths::Data(baseDir).c_str()) != INVALID_FILE_ATTRIBUTES && !ReadRecoveryFile(recoveryPath, hidden)) ||
            !ReadRecoveryFile(baseDir + L"\\restore-icons.ini", hidden) || !ReadRecoveryFile(baseDir + L"\\restore-icons.tsv", hidden)) {
            TrayCli::Output("Cannot read restore-icons.ini\r\n", STD_ERROR_HANDLE);
            return 2;
        }
        auto snapshot = TrayPanel::UniqueIcons(ReadTrayLocations(), TrayOwner((ULONG_PTR)existing)); matcher.ResolveGroups(snapshot);
        TrayPanel::ResolveHints(snapshot, settingsConfig, {}, ExplorerProbe());
        return TrayCli::Output(TrayCli::Report(snapshot, settingsConfig, args == L"--panel"));
    }
    bool restore = args == L"--restore";
    if (existing || args == L"--stop" || args == L"--reload") {
        UINT msg = args == L"--stop" ? StopApp : args == L"--reload" ? RefreshApp : restore ? RestoreAllApp : WM_COMMAND;
        if (existing && args != L"--background") PostMessageW(existing, msg, msg == WM_COMMAND ? SettingsCommand : 0, 0);
        return 0;
    }
    InstanceLock instanceLock(restore ? 10000 : 3000); if (!instanceLock.acquired) return restore ? 1 : 0;
    PrepareRuntimeFiles();
    auto configText = LoadSettings();
    if (restore) {
        settingsConfig.foldIcons = false;
        TrayConfig::PauseFolding(configPath);
        MigrateLegacyRecovery();
        return RetryRestore() ? 0 : 1;
    }
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES}; InitCommonControlsEx(&common);
    appFont = UiStyle::MessageFont(GetDpiForSystem()); appIcon = MakeAppIcon();
    UiStyle::Register(AppClass, MainProc, appIcon);
    UiStyle::Register(PopupClass, PopupProc, appIcon, CS_DBLCLKS | CS_DROPSHADOW, COLOR_BTNFACE);
    UiStyle::Register(L"Crli.TrayGroups.Resources", ResourceProc, appIcon);
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    DebugLog::Write(L"START version=" TRAYGROUPS_VERSION_W L" exe=" + ExePath() + L" config=" + configPath);
    if (GetFileAttributesW(configPath.c_str()) == INVALID_FILE_ATTRIBUTES && SaveSettings()) configText = ReadText(configPath);
    MigrateLegacyRecovery();
    RestoreHidden();
    mainWindow = CreateWindowExW(WS_EX_TOOLWINDOW, AppClass, L"TrayGroups 托盘分组器", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!mainWindow) return 1;
    ShowWindow(mainWindow, SW_HIDE);
    CaptureTimer::Initialize(mainWindow, baseDir, std::move(configText));
    WTSRegisterSessionNotification(mainWindow, NOTIFY_FOR_THIS_SESSION);
    if (!hidden.empty()) {
        settingsConfig.foldIcons = false;
        EnsureRecoveryGuard();
        SetTimer(mainWindow, RestoreTimer, 200, nullptr);
    }
    Refresh();
    SetTimer(mainWindow, RefreshTimer, 30000, nullptr);
    if (args != L"--background") ShowSettings();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (ProcessSettingsMessage(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (appFont) DeleteObject(appFont);
    appIcon = nullptr;
    return 0;
}
#endif
