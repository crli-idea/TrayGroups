#include "../common/Win32.h"

#include "../capture/CaptureTimer.h"
#include "../common/AppPaths.h"
#include "../common/AppVersion.h"
#include "../common/DebugLog.h"
#include "../common/NativeResources.h"
#include "../common/TraySupport.h"
#include "../config/PortableIni.h"
#include "../config/TrayConfig.h"
#include "../explorer/Toolbar.h"
#include "../explorer/TrayAccess.h"
#include "../tray/TrayIdentity.h"
#include "../tray/TrayPanel.h"
#include "../ui/TraySettingsIds.h"
#include "../update/UpdateHost.h"
#include "AppEvents.h"
#include "Application.h"
#include "TrayCli.h"
#include <map>
#include <set>
#include <windowsx.h>
#include <wtsapi32.h>

using namespace Explorer;
using namespace TraySupport;
using namespace TrayIdentity;
using TrayPanel::CallbackSequence;
using TrayPanel::FriendlyIconName;

static Application    app;
static constexpr auto AppClass = Update::HostClass, PopupClass = L"Crli.TrayGroups.Popup";
// 主程序仅负责将配置变化同步到日志及窗口，不承担 INI 解析。
static std::wstring LoadSettings(bool reloadCapture = false) {
    std::wstring text;
    if (!PortableIni::Read(app.ini, text)) {
        app.LogError(L"无法读取 groups.ini，保留当前设置");
        return {};
    }
    app.rules.config.Parse(text);
    if (reloadCapture)
        CaptureTimer::ReloadPreferences(text);
    DebugLog::enabled = app.rules.config.debugLogging;
    return text;
}
static bool SaveSettings() {
    app.rules.config.debugLogging = DebugLog::enabled.load();
    return app.rules.config.Save(app.ini);
}
static void RememberSettingsPosition(HWND h) {
    if (IsIconic(h))
        return;
    RECT r;
    if (GetWindowRect(h, &r) && !app.rules.config.SaveWindowPosition(app.ini, r.left, r.top))
        app.LogError(L"无法保存设置窗口位置");
}

static HICON MakeAppIcon() {
    HICON embedded = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0);
    // 正式版与测试版都嵌入 T 图标。资源不可用时复制系统图标，保持句柄独立所有权。
    return embedded ? embedded : CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
}
void Application::DeleteNotifications() {
    if (!registered)
        return;
    NOTIFYICONDATAW n = {sizeof(n), window, TrayIconId};
    Shell_NotifyIconW(NIM_DELETE, &n);
    registered = false;
}
void Application::SyncNotifications() {
    if (registered)
        return;
    if (!icon)
        icon = MakeAppIcon();
    NOTIFYICONDATAW n{sizeof(n), window, TrayIconId, NIF_MESSAGE | NIF_ICON | NIF_TIP, TrayCallback, icon};
    wcscpy_s(n.szTip, L"TrayGroups " TRAYGROUPS_VERSION_W L" · 左键分组和截图，右键菜单");
    BOOL added = Shell_NotifyIconW(NIM_ADD, &n);
    if (!added) {
        DWORD error = GetLastError();
        added       = Shell_NotifyIconW(NIM_MODIFY, &n);
        DebugLog::Write(L"TRAY add failed win32=" + std::to_wstring(error) + L" modify-existing=" + std::to_wstring(added));
    }
    if (added) {
        n.uVersion     = NOTIFYICON_VERSION_4;
        BOOL versioned = Shell_NotifyIconW(NIM_SETVERSION, &n);
        DebugLog::Write(L"TRAY registered id=" + std::to_wstring(TrayIconId) + L" version4=" + std::to_wstring(versioned));
        registered = true;
    } else {
        LogError(L"添加 T 图标失败，Win32=" + std::to_wstring(GetLastError()));
    }
}

void Application::Refresh(bool restore) {
    // 常驻刷新只扫描元数据。用户打开界面时再取图标副本，减少句柄和内存开销。
    if (refreshing)
        return;
    refreshing = true;
    if (restore)
        RestoreHidden();
    auto current = ScanIcons(false);
    ResolveAndRefine(icons, current);
    // 展开向上箭头时，Explorer 可能暂时查不到已隐藏的 GUID。保留上次同一图标的候选。
    TrayPanel::ResolveHints(current, rules.config, icons, ExplorerProbe());
    icons = std::move(current);
    SyncNotifications();
    if (RestoreUnassigned())
        FoldAssigned(true);
    refreshing = false;
}
static void ClosePopup() {
    if (app.panel.window)
        DestroyWindow(app.panel.window);
}
static void ShowSettings(int page = GroupsPage);
static bool HandleTrayCommand(UINT command);
#include "views/NativeTrayPanel.inl"
static void CheckForUpdates() {
    HWND owner = app.sheet.window ? app.sheet.window : app.window;
    if (Update::Running()) {
        MessageBoxW(owner, L"更新窗口已打开，请完成当前检查。", L"TrayGroups", MB_ICONINFORMATION);
    } else if (app.phase == TraySession::Phase::Running && !Update::Start(app.root)) {
        MessageBoxW(owner, L"无法启动更新器，请检查程序目录的写入权限。", L"TrayGroups", MB_ICONWARNING);
    }
}
#include "views/ResourceWindow.inl"
#include "views/TraySettings.inl"
static void ContinueRestoring() {
    // 恢复可重试，失败记录不能清空；退出还要同时等截图工作线程完成。
    app.RestoreHidden();
    bool         pending = !app.recovery.healthy || !app.recovery.records.empty();
    std::wstring status =
        pending ? L"仍有 " + std::to_wstring(app.recovery.records.size()) + L" 个图标待恢复，记录已保留" : L"本程序隐藏的图标已全部恢复";
    if (!app.recovery.healthy)
        status = L"恢复记录无法处理，文件已保留，请查看日志";
    DebugLog::Write(L"RESTORE status=" + status);
    if (app.sheet.window)
        SetWindowTextW(app.sheet.window, (L"TrayGroups 设置 · " + status).c_str());
    if (pending && app.recovery.healthy && ++app.restoreAttempts < 10 && app.window)
        SetTimer(app.window, RestoreTimer, 200, nullptr);
    else {
        KillTimer(app.window, RestoreTimer);
        if (pending)
            app.LogError(status);
        if (app.phase == TraySession::Phase::Stopping && !pending && !CaptureTimer::IsBusy())
            DestroyWindow(app.window);
    }
}
static void CancelRefold() {
    ClosePopup();
    app.CloseMenuOverflow();
    KillTimer(app.window, ReFoldTimer);
    app.refoldAttempts = 0;
}
static void RestoreAllOwnedIcons() {
    CancelRefold();
    app.restoreAttempts        = 0;
    app.rules.config.foldIcons = false;
    if (!TrayConfig::PauseFolding(app.ini))
        app.LogError(L"折叠已暂停，但暂停设置未能保存");
    ContinueRestoring();
    if (app.sheet.window) {
        app.sheet.draft.config.foldIcons = false;
        FillSettings();
    }
}
#include "TrayCommands.inl"
// 回调只负责投递动作，避免在 Explorer 的通知栈中打开菜单。
static void QueueTrayAction(HWND h, WPARAM w, LPARAM l) {
    auto click = AppEvents::Decode(w, l);
    if (click.event != WM_MOUSEMOVE)
        DebugLog::Write(L"TRAY callback id=" + std::to_wstring(click.id) + L" event=" + std::to_wstring(click.event) + L" known=" +
                        std::to_wstring(app.registered && click.id == TrayIconId));
    // Explorer 仍可能保留 T，不能因注册缓存丢失而禁用点击。
    if (click.action != AppEvents::Action::Ignore)
        PostMessageW(h, TrayActionMessage, (WPARAM)click.action, click.action == AppEvents::Action::TogglePanel ? click.id : 0);
}
static constexpr AppEvents::Timers timers{[] { CaptureTimer::OnTimer(); }, ContinueRestoring, [] { app.CheckAfterClick(); }, [] { app.Refresh(); }};
static LRESULT                     RequestUpdateExit(HWND h, WPARAM pid) {
    // 下载期间可能又编辑了设置。安装前在 UI 线程做最后一次检查。
    if (!Update::Running() || pid != Update::childId || app.phase != TraySession::Phase::Running ||
        (app.sheet.window && IsWindowEnabled(GetDlgItem(app.sheet.window, IDC_APPLY))))
        return 0;
    auto guard = app.recovery.guard ? GetProcessId(app.recovery.guard) : 0;
    if (!PostMessageW(h, StopApp, 0, 0))
        return 0;
    return guard ? guard : Update::NoGuard;
}
static void BeginStop(HWND h) {
    DebugLog::Write(L"STOP requested busy=" + std::to_wstring(CaptureTimer::IsBusy()));
    app.SetPhase(TraySession::Phase::Stopping);
    CaptureTimer::PrepareStop();
    KillTimer(h, RefreshTimer);
    CancelRefold();
    ContinueRestoring();
}
static void ShutdownApp(HWND h) {
    app.SetPhase(TraySession::Phase::Destroying);
    KillTimer(h, RefreshTimer);
    CancelRefold();
    if (app.sheet.window)
        DestroyWindow(app.sheet.window);
    if (app.resources.window)
        DestroyWindow(app.resources.window);
    CaptureTimer::Shutdown();
    app.RestoreHidden();
    app.DeleteNotifications();
    app.icons.clear();
    PostQuitMessage(0);
}
static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (app.taskbarCreated && msg == app.taskbarCreated) {
        app.registered = false;
        if (app.phase == TraySession::Phase::Running) {
            SetTimer(h, RefreshTimer, 30000, nullptr);
            app.RestoreHidden();
            app.Refresh();
        }
        return 0;
    }
    switch (msg) {
    case TrayCallback:
        QueueTrayAction(h, w, l);
        return 0;
    case TrayActionMessage:
        if (app.phase != TraySession::Phase::Running)
            return 0;
        if (w == (WPARAM)AppEvents::Action::OpenMenu)
            RootMenu();
        else if (w == (WPARAM)AppEvents::Action::TogglePanel && l == TrayIconId)
            app.panel.window ? ClosePopup() : ShowGroups();
        return 0;
    case WM_TIMER:
        timers.Dispatch(w, app.phase == TraySession::Phase::Running, app.panel.window || app.sheet.window);
        return 0;
    case Update::RequestExit:
        return RequestUpdateExit(h, w);
    case StopApp:
        BeginStop(h);
        return 0;
    case WM_DESTROY:
        ShutdownApp(h);
        return 0;
    case WM_CLOSE:
        PostMessageW(h, StopApp, 0, 0);
        return 0;
    case RestoreAllApp:
        RestoreAllOwnedIcons();
        return 0;
    case RefreshApp:
        LoadSettings(true);
        app.Refresh(!app.rules.config.foldIcons);
        ReloadSettingsPage();
        return 0;
    case WM_COMMAND:
        if (HandleTrayCommand(LOWORD(w)))
            return 0;
        break;
    case WM_POWERBROADCAST:
        if (w != PBT_APMRESUMEAUTOMATIC)
            break;
        [[fallthrough]];
    case WM_TIMECHANGE:
        CaptureTimer::Reschedule();
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        CaptureTimer::OnSessionChange(w);
        return 0;
    case WM_QUERYENDSESSION:
        if (CaptureTimer::IsBusy())
            return FALSE;
        app.SetPhase(TraySession::Phase::Stopping);
        app.RestoreHidden();
        return app.recovery.healthy && app.recovery.records.empty();
    case WM_ENDSESSION:
        if (!w) {
            app.SetPhase(TraySession::Phase::Running);
            SetTimer(h, RefreshTimer, 30000, nullptr);
        }
        return 0;
    case CaptureTimer::IntegratedDone:
        CaptureTimer::OnCompletion(w != 0);
        if (app.panel.window)
            SetDlgItemTextW(app.panel.window, CaptureStatusControl, CaptureTimer::StatusText(true).c_str());
        if (app.phase == TraySession::Phase::Stopping)
            PostMessageW(h, StopApp, 0, 0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
#ifndef NATIVE_TEST_BUILD
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR cmd, int) {
    app.root = ExePath();
    app.root.resize(app.root.find_last_of(L'\\'));
    app.ini           = PortableIni::Path(app.root);
    app.recovery.path = AppPaths::Data(app.root) + L"\\restore-icons.ini";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring args = Trim(cmd ? cmd : L"");
    if (args.find(L"--recovery-watch ") == 0)
        return app.RunRecoveryWatch(args.substr(17));
    HWND existing = FindWindowW(AppClass, nullptr);
    if (args == L"--list" || args == L"--panel") {
        // 独立只读快照：不调用 Refresh，避免注册 T、折叠、恢复或写入配置。
        app.rules.config.Load(app.ini);
        if ((GetFileAttributesW(AppPaths::Data(app.root).c_str()) != INVALID_FILE_ATTRIBUTES &&
             !ReadRecoveryFile(app.recovery.path, app.recovery.records)) ||
            !ReadRecoveryFile(app.root + L"\\restore-icons.ini", app.recovery.records) ||
            !ReadRecoveryFile(app.root + L"\\restore-icons.tsv", app.recovery.records)) {
            TrayCli::Output("Cannot read restore-icons.ini\r\n", STD_ERROR_HANDLE);
            return 2;
        }
        auto snapshot = app.ReadTray(false, TrayOwner((ULONG_PTR)existing));
        TrayPanel::ResolveHints(snapshot, app.rules.config, {}, ExplorerProbe());
        return TrayCli::Output(TrayCli::Report(snapshot, app.rules.config, args == L"--panel"));
    }
    bool restore = args == L"--restore";
    if (existing || args == L"--stop" || args == L"--reload") {
        UINT msg = args == L"--stop" ? StopApp : args == L"--reload" ? RefreshApp : restore ? RestoreAllApp : WM_COMMAND;
        if (existing && args != L"--background")
            PostMessageW(existing, msg, msg == WM_COMMAND ? WPARAM(SettingsCommand) : 0, 0);
        return 0;
    }
    InstanceLock instanceLock(restore ? 10000 : 3000);
    if (!instanceLock.acquired)
        return restore ? 1 : 0;
    auto directory    = AppPaths::Prepare(app.root);
    app.recovery.path = directory + L"\\restore-icons.ini";
    DebugLog::Initialize(directory);
    auto configText = LoadSettings();
    if (restore) {
        app.rules.config.foldIcons = false;
        TrayConfig::PauseFolding(app.ini);
        app.MigrateLegacyRecovery();
        return app.RetryRestore() ? 0 : 1;
    }
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&common);
    app.font = UiStyle::MessageFont(GetDpiForSystem());
    app.icon = MakeAppIcon();
    UiStyle::Register(AppClass, MainProc, app.icon);
    UiStyle::Register(PopupClass, PopupProc, app.icon, CS_DBLCLKS | CS_DROPSHADOW, COLOR_BTNFACE);
    UiStyle::Register(L"Crli.TrayGroups.Resources", ResourceProc, app.icon);
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    DebugLog::Write(L"START version=" TRAYGROUPS_VERSION_W L" exe=" + ExePath() + L" config=" + app.ini);
    if (GetFileAttributesW(app.ini.c_str()) == INVALID_FILE_ATTRIBUTES && SaveSettings())
        configText = ReadText(app.ini);
    app.MigrateLegacyRecovery();
    app.RestoreHidden();
    app.window = CreateWindowExW(WS_EX_TOOLWINDOW, AppClass, L"TrayGroups 托盘分组器", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!app.window)
        return 1;
    ShowWindow(app.window, SW_HIDE);
    CaptureTimer::Initialize(app.window, app.root, std::move(configText));
    if (!app.recovery.records.empty()) {
        app.rules.config.foldIcons = false;
        app.EnsureRecoveryGuard();
        SetTimer(app.window, RestoreTimer, 200, nullptr);
    }
    app.Refresh();
    SetTimer(app.window, RefreshTimer, 30000, nullptr);
    if (args != L"--background")
        ShowSettings();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (ProcessSettingsMessage(msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (app.font)
        DeleteObject(app.font);
    app.icon = nullptr;
    return 0;
}
#endif
