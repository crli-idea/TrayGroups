#include "../common/Win32.h"

#include "../common/AppPaths.h"
#include "../common/AppVersion.h"
#include "../common/Bundle.h"
#include "../common/DebugLog.h"
#include "../common/tg/win32/Controls.h"
#include "../update/UpdateProtocol.h"
#include "Application.h"
#include "FormCommand.h"
using namespace TraySupport;
// 主程序仅负责将配置变化同步到日志及窗口，不承担 YAML 解析。
std::optional<Config::Node> Application::LoadSettings(bool reloadPlugins) {
    Config::Node profile;
    if (!Config::Read(tray.profilePath, profile)) {
        tray.LogError(L"无法读取 groups.yml，保留当前设置");
        return {};
    }
    if (reloadPlugins && !plugins.CanReconfigure(*this)) {
        tray.LogError(L"请在后台任务完成并应用或取消设置后重新加载插件");
        return {};
    }
    tray.rules.config.Parse(profile);
    if (reloadPlugins) {
        plugins.Configure(*this, profile, true);
        sheet.Reload();
    }
    DebugLog::enabled = tray.rules.config.debugLogging;
    return profile;
}
HICON MakeAppIcon() {
    HICON embedded = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0);
    // 正式版与测试版都嵌入 T 图标。资源不可用时复制系统图标，保持句柄独立所有权。
    return embedded ? embedded : CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
}
static constexpr UINT RefreshInterval = 30000;

void Application::ShowSettings(int page) {
    panel.Close();
    sheet.Show(tray, window, icon, page, plugins.Enabled());
}
ResourceStats Application::Stats() const {
    auto capture = plugins.Enabled().Capture();
    return {tray.rules.config.GroupNames().size(),
            tray.icons.size(),
            tray.recovery.records.size(),
            tray.forwardingFailures,
            capture ? std::optional{capture->peak()} : std::nullopt,
            tray.lastError};
}
LRESULT Application::RequestExit() {
    if (!Running() || plugins.Editing() || sheet.HasChanges() || !PostMessageW(window, StopApp, 0, 0))
        return 0;
    auto guard = tray.recovery.guard ? GetProcessId(tray.recovery.guard) : 0;
    return guard ? guard : Update::NoGuard;
}
void Application::RefreshStatus() {
    if (panel.window && panel.status)
        SetDlgItemTextW(panel.window, CaptureStatusControl, panel.status(true).c_str());
}
bool Application::Forward(const TrayItem& identity, int action, POINT pos) {
    Plugins::Call guard(plugins);
    auto          groups = plugins.Enabled().Groups();
    return groups && groups->forward(GroupState(), identity, action, pos);
}
void Application::ShowGroups() {
    auto groups = plugins.Enabled().Groups();
    if (!groups)
        return ShowSettings();
    Plugins::Call guard(plugins);
    panel.Close();
    groups->refresh(tray, false);
    OpenTrayPanel();
}
void Application::OpenTrayPanel(POINT position) {
    auto groups = plugins.Enabled().Groups();
    if (!groups)
        return;
    panel.activate = [this](const TrayItem& item, int action, POINT point) { Forward(item, action, point); };
    plugins.PopulatePanel(panel);
    groups->open(tray, panel, window, position);
    if (!panel.window)
        tray.LogError(L"无法打开分组面板");
}
void Application::ContinueRestoring() {
    // 恢复可重试，失败记录不能清空；退出还要同时等截图工作线程完成。
    plugins.RunGroups(*this);
    auto&        recovery = tray.recovery;
    std::wstring status   = L"本程序隐藏的图标已全部恢复";
    if (!recovery.healthy)
        status = L"恢复记录无法处理，文件已保留，请查看日志";
    else if (recovery.Pending())
        status = L"仍有 " + std::to_wstring(recovery.records.size()) + L" 个图标待恢复，记录已保留";
    DebugLog::Write(L"RESTORE status=" + status);
    if (sheet.window)
        SetWindowTextW(sheet.window, (L"TrayGroups 设置 · " + status).c_str());
    if (recovery.Pending() && ++tray.restoreAttempts < 10 && window && SetTimer(window, RestoreTimer, 200, nullptr))
        return;
    KillTimer(window, RestoreTimer);
    if (!recovery.Complete())
        tray.LogError(status);
    else if (tray.phase == TraySession::Phase::Stopping && !plugins.Busy())
        DestroyWindow(window);
}
void Application::CancelRefold() {
    panel.Close();
    if (auto groups = plugins.Enabled().Groups())
        groups->cancel(tray);
    KillTimer(window, ReFoldTimer);
    refoldAttempts = 0;
}
void Application::DisableGroups() {
    CancelRefold();
    tray.restoreAttempts = 0;
    ContinueRestoring();
    tray.icons.clear();
}
void Application::PauseFolding() {
    tray.restoreAttempts        = 0;
    tray.rules.config.foldIcons = false;
    if (!TrayConfig::PauseFolding(tray.profilePath))
        LogError(L"折叠已暂停，但暂停设置未能保存");
}
void Application::RestoreAllOwnedIcons() {
    CancelRefold();
    PauseFolding();
    ContinueRestoring();
    sheet.Reload(true);
}
void Application::Shutdown(bool destroying) {
    tray.SetPhase(destroying ? TraySession::Phase::Destroying : TraySession::Phase::Stopping);
    KillTimer(window, RefreshTimer);
    CancelRefold();
    if (!destroying) {
        DebugLog::Write(L"STOP requested busy=" + std::to_wstring(plugins.Busy()));
        plugins.PrepareStop();
        ContinueRestoring();
        return;
    }
    if (sheet.window)
        DestroyWindow(sheet.window);
    plugins.RunGroups(*this);
    RemovePropW(window, Update::Ready);
    plugins.Shutdown();
    tray.icons.clear();
    PostQuitMessage(0);
}
LRESULT Application::Handle(HWND h, UINT msg, WPARAM w, LPARAM l) {
    const bool running = Running();
    if (taskbarCreated && msg == taskbarCreated) {
        if (running) {
            plugins.Notify(TG_EVENT_SHELL_RESTART);
            Plugins::Call guard(plugins);
            if (auto groups = plugins.Enabled().Groups())
                groups->refresh(tray, true);
            SetTimer(h, RefreshTimer, RefreshInterval, nullptr);
        }
        return 0;
    }
    if (msg == WM_COPYDATA)
        return FormCommand::Receive(*this, reinterpret_cast<const COPYDATASTRUCT*>(l));
    if (auto result = plugins.Message(*this, msg, w, l))
        return *result;
    switch (msg) {
    case TrayCallback:
        if (running)
            plugins.Notify(TG_EVENT_TRAY, w, l);
        return 0;
    case TrayActionMessage:
        if (running && w == TG_ACTION_MENU)
            RootMenu();
        else if (running && w == TG_ACTION_PANEL)
            panel.window ? panel.Close() : ShowGroups();
        return 0;
    case WM_TIMER: {
        if (w == StopApp) {
            KillTimer(h, StopApp);
            PostMessageW(h, StopApp, 0, 0);
            return 0;
        }
        auto timer = AppEvents::Timer(w, running, panel.window || sheet.window);
        if (timer == RestoreTimer)
            ContinueRestoring();
        else if (timer == ReFoldTimer) {
            Plugins::Call guard(plugins);
            if (auto groups = plugins.Enabled().Groups())
                groups->checkAfterClick(GroupState());
        } else if (timer == RefreshTimer) {
            plugins.Notify(TG_EVENT_REFRESH);
            Plugins::Call guard(plugins);
            if (auto groups = plugins.Enabled().Groups())
                groups->refresh(tray, false);
        }
        return 0;
    }
    case StopApp:
        if (plugins.Editing() || plugins.InCallback() || (sheet.window && !IsWindowEnabled(sheet.window))) {
            SetTimer(h, StopApp, 100, nullptr);
            return 0;
        }
        [[fallthrough]];
    case WM_DESTROY:
        Shutdown(msg == WM_DESTROY);
        return 0;
    case WM_CLOSE:
        PostMessageW(h, StopApp, 0, 0);
        return 0;
    case RestoreAllApp:
        RestoreAllOwnedIcons();
        return 0;
    case RefreshApp:
        if (running)
            LoadSettings(true);
        return 0;
    case WM_COMMAND:
        HandleTrayCommand(LOWORD(w));
        return 0;
    case WM_QUERYENDSESSION:
        if (plugins.Busy())
            return FALSE;
        tray.SetPhase(TraySession::Phase::Stopping);
        plugins.RunGroups(*this);
        return tray.recovery.Complete();
    case WM_ENDSESSION:
        if (!w) {
            tray.SetPhase(TraySession::Phase::Running);
            SetTimer(h, RefreshTimer, RefreshInterval, nullptr);
        }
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
    auto&       tray   = app.tray;
    const auto  exe    = ExePath();
    tray.root          = exe.substr(0, exe.find_last_of(L'\\'));
    tray.profilePath   = Config::Path(tray.root);
    tray.recovery.path = AppPaths::Data(tray.root) + L"\\restore-icons.ini";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto args = Trim(cmd ? cmd : L"");
    if (args.starts_with(L"--extension "))
        return Plugins::Worker(app, args.substr(12));
    if (auto result = app.plugins.Helper(app, args))
        return *result;
    if (args.starts_with(L"--recovery-watch ")) {
        DebugLog::Initialize(AppPaths::Data(tray.root));
        return app.plugins.RunGroups(app, args);
    }
    HWND existing = FindWindowW(Update::HostClass, nullptr);
    if (args.starts_with(L"--form") || args.starts_with(L"--plugin"))
        return FormCommand::Dispatch(app, args, existing);
    if (args == L"--list" || args == L"--panel") {
        // 独立只读快照：不调用 Refresh，避免注册 T、折叠、恢复或写入配置。
        Config::Node profile;
        if (!Config::Read(tray.profilePath, profile))
            return 2;
        tray.rules.config.Parse(profile);
        return app.plugins.RunGroups(app, args, existing);
    }
    bool restore = args == L"--restore";
    if (existing || args == L"--stop" || args == L"--reload") {
        UINT msg = args == L"--stop" ? StopApp : args == L"--reload" ? RefreshApp : restore ? RestoreAllApp : WM_COMMAND;
        if (existing && args != L"--background")
            PostMessageW(existing, msg, msg == WM_COMMAND ? WPARAM(args == L"--menu" ? IDC_FEATURE_MENU : SettingsCommand) : 0, 0);
        return 0;
    }
    InstanceLock instanceLock(restore ? 10000 : 3000);
    if (!instanceLock.acquired)
        return restore ? 1 : 0;
    AppPaths::EnsureData(tray.root);
    DebugLog::Initialize(AppPaths::Data(tray.root));
    if (!restore && GetFileAttributesW(tray.profilePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        PendingFile defaults;
        if (!Bundle::Extract(nullptr, 309, tray.profilePath, defaults) || !defaults.Commit(tray.profilePath, false)) {
            tray.LogError(L"无法创建 groups.yml，原配置未改动");
            return 1;
        }
    }
    auto profile = app.LoadSettings();
    if (restore) {
        app.PauseFolding();
        return app.plugins.RunGroups(app, args);
    }
    if (!profile) {
        app.plugins.RunGroups(app);
        return 2;
    }
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&common);
    app.icon = MakeAppIcon();
    tg::win32::Register(Update::HostClass, MainProc, app.icon);
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    DebugLog::Write(L"START version=" TRAYGROUPS_VERSION_W L" exe=" + exe + L" config=" + tray.profilePath);
    app.plugins.RunGroups(app);
    app.window =
        CreateWindowExW(WS_EX_TOOLWINDOW, Update::HostClass, L"TrayGroups 托盘分组器", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, &app);
    if (!app.window)
        return 1;
    if (!tray.recovery.records.empty()) {
        tray.rules.config.foldIcons = false;
        SetTimer(app.window, RestoreTimer, 200, nullptr);
    }
    SetTimer(app.window, RefreshTimer, RefreshInterval, nullptr);
    app.plugins.Configure(app, *profile, false);
    SetPropW(app.window, Update::Ready, (HANDLE)1);
    if (args == L"--menu")
        PostMessageW(app.window, WM_COMMAND, IDC_FEATURE_MENU, 0);
    else if (args != L"--background")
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
