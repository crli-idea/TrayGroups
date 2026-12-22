#include "../common/Win32.h"

#include "../capture/CaptureTimer.h"
#include "../common/AppPaths.h"
#include "../common/AppVersion.h"
#include "../common/DebugLog.h"
#include "../ui/UiStyle.h"
#include "../update/UpdateHost.h"
#include "AppEvents.h"
#include "Application.h"
#include "TrayCli.h"
#include <wtsapi32.h>
using namespace TraySupport;
// 主程序仅负责将配置变化同步到日志及窗口，不承担 INI 解析。
std::wstring Application::LoadSettings(bool reloadCapture) {
    std::wstring text;
    if (!ReadText(tray.ini, text)) {
        tray.LogError(L"无法读取 groups.ini，保留当前设置");
        return {};
    }
    tray.rules.config.Parse(text);
    if (reloadCapture)
        CaptureTimer::ReloadPreferences(text);
    DebugLog::enabled = tray.rules.config.debugLogging;
    return text;
}
bool Application::SaveSettings() {
    tray.rules.config.debugLogging = DebugLog::enabled.load();
    return tray.rules.config.Save(tray.ini);
}
HICON MakeAppIcon() {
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
    NOTIFYICONDATAW n{sizeof(n), window, TrayIconId, NIF_MESSAGE | NIF_ICON | NIF_TIP, TrayCallback, icon};
    wcscpy_s(n.szTip, L"TrayGroups " TRAYGROUPS_VERSION_W L" · 左键分组和截图，右键菜单");
    BOOL added = Shell_NotifyIconW(NIM_ADD, &n);
    if (!added) {
        DWORD error = GetLastError();
        added       = Shell_NotifyIconW(NIM_MODIFY, &n);
        DebugLog::Write(L"TRAY add failed win32=" + std::to_wstring(error) + L" modify-existing=" + std::to_wstring(added));
    }
    n.uVersion = NOTIFYICON_VERSION_4;
    registered = added && Shell_NotifyIconW(NIM_SETVERSION, &n);
    if (registered) {
        DebugLog::Write(L"TRAY registered id=" + std::to_wstring(TrayIconId) + L" version4=1");
        return;
    }
    tray.LogError(L"注册 T 图标失败，Win32=" + std::to_wstring(GetLastError()));
    if (added)
        Shell_NotifyIconW(NIM_DELETE, &n);
}

static constexpr int ReFoldChecks = 6;
bool                 Application::Forward(const TrayItem& identity, int action, POINT pos) {
    auto [ok, anchored] = tray.SendClick(identity, action, pos);
    bool refreshNow     = anchored;
    if (ok && tray.rules.config.foldIcons && window) {
        refoldAttempts = ReFoldChecks;
        refreshNow     = !SetTimer(window, ReFoldTimer, tray.openedOverflow ? 80 : 250, nullptr);
    }
    if (refreshNow) {
        tray.CloseMenuOverflow();
        tray.Refresh();
    }
    return ok;
}
void Application::CheckAfterClick() {
    if (refoldAttempts <= 0)
        return;
    if (tray.openedOverflow) {
        tray.CloseMenuOverflow();
        SetTimer(window, ReFoldTimer, 250, nullptr);
    }
    // 首次收回借给菜单的图标，最后一次核对重建、迁移或换了命令号的图标。
    if (!panel.window && !sheet.window && (refoldAttempts == ReFoldChecks || refoldAttempts == 1 || tray.NeedsReFoldScan()))
        tray.Refresh();
    if (--refoldAttempts <= 0)
        KillTimer(window, ReFoldTimer);
}
void Application::OpenTrayPanel(POINT position) {
    panel.activate = [this](const TrayItem& item, int action, POINT point) { Forward(item, action, point); };
    panel.status   = CaptureTimer::StatusText;
    panel.folding  = tray.rules.config.foldIcons;
    panel.Open(window, position, tray.rules.config.panel, tray.PreparePanel());
    if (!panel.window)
        tray.LogError(L"无法打开分组面板");
}
void Application::ShowGroups() {
    panel.Close();
    tray.Refresh();
    OpenTrayPanel();
}
void Application::ContinueRestoring() {
    // 恢复可重试，失败记录不能清空；退出还要同时等截图工作线程完成。
    tray.RestoreHidden();
    bool         pending = !tray.recovery.healthy || !tray.recovery.records.empty();
    std::wstring status =
        pending ? L"仍有 " + std::to_wstring(tray.recovery.records.size()) + L" 个图标待恢复，记录已保留" : L"本程序隐藏的图标已全部恢复";
    if (!tray.recovery.healthy)
        status = L"恢复记录无法处理，文件已保留，请查看日志";
    DebugLog::Write(L"RESTORE status=" + status);
    if (sheet.window)
        SetWindowTextW(sheet.window, (L"TrayGroups 设置 · " + status).c_str());
    if (pending && tray.recovery.healthy && ++tray.restoreAttempts < 10 && window)
        SetTimer(window, RestoreTimer, 200, nullptr);
    else {
        KillTimer(window, RestoreTimer);
        if (pending)
            tray.LogError(status);
        if (tray.phase == TraySession::Phase::Stopping && !pending && !CaptureTimer::IsBusy())
            DestroyWindow(window);
    }
}
void Application::CancelRefold() {
    panel.Close();
    tray.CloseMenuOverflow();
    KillTimer(window, ReFoldTimer);
    refoldAttempts = 0;
}
void Application::RestoreAllOwnedIcons() {
    CancelRefold();
    tray.restoreAttempts        = 0;
    tray.rules.config.foldIcons = false;
    if (!TrayConfig::PauseFolding(tray.ini))
        tray.LogError(L"折叠已暂停，但暂停设置未能保存");
    ContinueRestoring();
    if (sheet.window) {
        sheet.edit.draft.config.foldIcons = false;
        sheet.Fill(tray.ScanIcons(true));
    }
}
LRESULT Application::Handle(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (taskbarCreated && msg == taskbarCreated) {
        registered = false;
        if (tray.phase == TraySession::Phase::Running) {
            SetTimer(h, RefreshTimer, 30000, nullptr);
            SyncNotifications();
            tray.Refresh(true);
        }
        return 0;
    }
    switch (msg) {
    case TrayCallback: {
        // 先退出 Explorer 的通知栈再打开窗口。
        auto action = AppEvents::Decode(l);
        if (action != AppEvents::Action::Ignore) {
            DebugLog::Write(L"TRAY callback event=" + std::to_wstring(LOWORD(l)));
            PostMessageW(h, TrayActionMessage, (WPARAM)action, 0);
        }
        return 0;
    }
    case TrayActionMessage:
        if (tray.phase != TraySession::Phase::Running)
            return 0;
        if (w == (WPARAM)AppEvents::Action::OpenMenu)
            RootMenu();
        else if (w == (WPARAM)AppEvents::Action::TogglePanel)
            panel.window ? panel.Close() : ShowGroups();
        return 0;
    case WM_TIMER: {
        auto timer = AppEvents::Timer(w, tray.phase == TraySession::Phase::Running, panel.window || sheet.window);
        if (timer == RestoreTimer)
            ContinueRestoring();
        else if (timer == CaptureTimer::IntegratedTimer)
            CaptureTimer::OnTimer();
        else if (timer == ReFoldTimer)
            CheckAfterClick();
        else if (timer == RefreshTimer) {
            SyncNotifications();
            tray.Refresh();
        }
        return 0;
    }
    case Update::RequestExit: {
        // 下载期间可能又编辑了设置。安装前在 UI 线程做最后一次检查。
        if (!Update::Running() || w != Update::childId || tray.phase != TraySession::Phase::Running ||
            (sheet.window && IsWindowEnabled(GetDlgItem(sheet.window, IDC_APPLY))))
            return 0;
        auto guard = tray.recovery.guard ? GetProcessId(tray.recovery.guard) : 0;
        return PostMessageW(h, StopApp, 0, 0) ? (guard ? guard : Update::NoGuard) : 0;
    }
    case StopApp:
    case WM_DESTROY:
        tray.SetPhase(msg == StopApp ? TraySession::Phase::Stopping : TraySession::Phase::Destroying);
        KillTimer(h, RefreshTimer);
        CancelRefold();
        if (msg == StopApp) {
            DebugLog::Write(L"STOP requested busy=" + std::to_wstring(CaptureTimer::IsBusy()));
            CaptureTimer::PrepareStop();
            ContinueRestoring();
            return 0;
        }
        for (HWND child : {sheet.window, resources.window})
            if (child)
                DestroyWindow(child);
        CaptureTimer::Shutdown();
        tray.RestoreHidden();
        DeleteNotifications();
        tray.icons.clear();
        PostQuitMessage(0);
        return 0;
    case WM_CLOSE:
        PostMessageW(h, StopApp, 0, 0);
        return 0;
    case RestoreAllApp:
        RestoreAllOwnedIcons();
        return 0;
    case RefreshApp:
        LoadSettings(true);
        tray.Refresh(!tray.rules.config.foldIcons);
        sheet.Reload();
        return 0;
    case WM_COMMAND:
        HandleTrayCommand(LOWORD(w));
        return 0;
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
        tray.SetPhase(TraySession::Phase::Stopping);
        tray.RestoreHidden();
        return tray.recovery.healthy && tray.recovery.records.empty();
    case WM_ENDSESSION:
        if (!w) {
            tray.SetPhase(TraySession::Phase::Running);
            SetTimer(h, RefreshTimer, 30000, nullptr);
        }
        return 0;
    case CaptureTimer::IntegratedDone:
        CaptureTimer::OnCompletion(w != 0);
        if (panel.window)
            SetDlgItemTextW(panel.window, CaptureStatusControl, CaptureTimer::StatusText(true).c_str());
        if (tray.phase == TraySession::Phase::Stopping)
            PostMessageW(h, StopApp, 0, 0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
#ifndef NATIVE_TEST_BUILD
static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* host = (Application*)GetWindowLongPtrW(h, GWLP_USERDATA);
    return host ? host->Handle(h, msg, w, l) : DefWindowProcW(h, msg, w, l);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR cmd, int) {
    Application app;
    auto&       tray = app.tray;
    tray.root        = ExePath();
    tray.root.resize(tray.root.find_last_of(L'\\'));
    tray.ini           = PortableIni::Path(tray.root);
    tray.recovery.path = AppPaths::Data(tray.root) + L"\\restore-icons.ini";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring args = Trim(cmd ? cmd : L"");
    if (args.starts_with(L"--recovery-watch "))
        return tray.RunRecoveryWatch(args.substr(17));
    HWND existing = FindWindowW(Update::HostClass, nullptr);
    if (args == L"--list" || args == L"--panel") {
        // 独立只读快照：不调用 Refresh，避免注册 T、折叠、恢复或写入配置。
        tray.rules.config.Load(tray.ini);
        if (GetFileAttributesW(AppPaths::Data(tray.root).c_str()) != INVALID_FILE_ATTRIBUTES &&
            !ReadRecoveryFile(tray.recovery.path, tray.recovery.records)) {
            TrayCli::Output("Cannot read restore-icons.ini\r\n", STD_ERROR_HANDLE);
            return 2;
        }
        auto snapshot = tray.ReadTray(false, TrayOwner((ULONG_PTR)existing));
        return TrayCli::Output(TrayCli::Report(std::move(snapshot), tray.rules.config, args == L"--panel"));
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
    AppPaths::EnsureData(tray.root);
    DebugLog::Initialize(AppPaths::Data(tray.root));
    auto configText = app.LoadSettings();
    if (restore) {
        tray.rules.config.foldIcons = false;
        TrayConfig::PauseFolding(tray.ini);
        return tray.RetryRestore() ? 0 : 1;
    }
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&common);
    app.icon = MakeAppIcon();
    UiStyle::Register(Update::HostClass, MainProc, app.icon);
    UiStyle::Register(PopupClass, PopupProc, app.icon, CS_DBLCLKS | CS_DROPSHADOW, COLOR_BTNFACE);
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    DebugLog::Write(L"START version=" TRAYGROUPS_VERSION_W L" exe=" + ExePath() + L" config=" + tray.ini);
    if (GetFileAttributesW(tray.ini.c_str()) == INVALID_FILE_ATTRIBUTES && app.SaveSettings())
        configText = ReadText(tray.ini);
    tray.RestoreHidden();
    app.window =
        CreateWindowExW(WS_EX_TOOLWINDOW, Update::HostClass, L"TrayGroups 托盘分组器", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, &app);
    if (!app.window)
        return 1;
    CaptureTimer::Initialize(app.window, tray.root, configText);
    if (!tray.recovery.records.empty()) {
        tray.rules.config.foldIcons = false;
        tray.EnsureRecoveryGuard();
        SetTimer(app.window, RestoreTimer, 200, nullptr);
    }
    app.SyncNotifications();
    tray.Refresh();
    SetTimer(app.window, RefreshTimer, 30000, nullptr);
    if (args != L"--background")
        app.ShowSettings();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (app.sheet.Process(msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
#endif
