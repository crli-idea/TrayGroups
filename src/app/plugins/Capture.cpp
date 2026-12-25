#include "../../common/Win32.h"

#include "../Application.h"
#include <wtsapi32.h>

namespace {
constexpr MenuAction commands[]{
    {IDC_CAPTURE_NOW, L"立即截图", [](Application&) { CaptureTimer::QueueCapture(); }},
    {PauseCommand, L"暂停定时截图", [](Application&) { CaptureTimer::TogglePause(); }},
    {IDC_CAPTURE_SETTINGS, L"设置保存目录和文件名…", [](Application& app) { app.ShowSettings(CapturePage); }},
    {CaptureResourcesCommand, L"截图资源占用", [](Application& app) { app.HandleTrayCommand(IDC_RESOURCES); }},
    {IDC_CAPTURE_FOLDER, L"打开截图目录", [](Application&) { CaptureTimer::OpenFolder(); }},
};
void Menu(const Application& app, HMENU menu) {
    NativeHandles::Unique<HMENU, DestroyMenu> sub(CreatePopupMenu());
    if (!sub)
        return;
    AppendMenuW(sub, MF_STRING | MF_DISABLED, 0, CaptureTimer::MenuStatus().c_str());
    AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    PluginMenu<commands>::Append(app, sub);
    if (CaptureTimer::IsPaused())
        CheckMenuItem(sub, PauseCommand, MF_BYCOMMAND | MF_CHECKED);
    if (!app.plugins.Has(PluginId::Resources))
        DeleteMenu(sub, CaptureResourcesCommand, MF_BYCOMMAND);
    if (AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(static_cast<HMENU>(sub)), L"定时截图"))
        sub.Release();
}
void Configure(Application& app, const std::wstring& text, bool start) {
    app.resources.capturePeak = CaptureTimer::PeakPrivateWorkingSet;
    if (start)
        CaptureTimer::Initialize(app.window, app.tray.root, text);
    else
        CaptureTimer::ReloadPreferences(text);
}
std::optional<LRESULT> Message(Application& app, UINT msg, WPARAM w, LPARAM) {
    switch (msg) {
    case WM_TIMER:
        if (w != CaptureTimer::IntegratedTimer)
            return {};
        if (app.tray.phase == TraySession::Phase::Running)
            CaptureTimer::OnTimer();
        return 0;
    case WM_POWERBROADCAST:
        if (w != PBT_APMRESUMEAUTOMATIC)
            return {};
        [[fallthrough]];
    case WM_TIMECHANGE:
        CaptureTimer::Reschedule();
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        CaptureTimer::OnSessionChange(w);
        return 0;
    case CaptureTimer::IntegratedDone:
        CaptureTimer::OnCompletion(w != 0);
        if (app.panel.window)
            SetDlgItemTextW(app.panel.window, CaptureStatusControl, CaptureTimer::StatusText(true).c_str());
        if (app.tray.phase == TraySession::Phase::Stopping)
            PostMessageW(app.window, StopApp, 0, 0);
        return 0;
    }
    return {};
}
void Footer(PanelWindow& panel, const PluginSet&) {
    panel.status  = CaptureTimer::StatusText;
    panel.buttons = {{IDC_CAPTURE_NOW, L"立即截图"}, {IDC_CAPTURE_SETTINGS, L"截图设置"}};
}
} // namespace
static const CaptureApi settings{CaptureTimer::GetPreferences, CaptureTimer::StagePreferences, CaptureTimer::ApplyPreferences,
                                 CaptureTimer::StatusText};
const Plugin            CapturePlugin{
    .id        = PluginId::Capture,
    .key       = L"Capture",
    .menu      = Menu,
    .command   = PluginMenu<commands>::Dispatch,
    .configure = Configure,
    .stop =
        [](Application& app) {
            app.resources.capturePeak = nullptr;
            CaptureTimer::Shutdown();
        },
    .message     = Message,
    .busy        = CaptureTimer::IsBusy,
    .prepareStop = [](Application&) { CaptureTimer::PrepareStop(); },
    .panel       = Footer,
    .capture     = &settings,
};
