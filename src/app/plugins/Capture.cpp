#include "../../common/Win32.h"

#include "../../capture/CaptureTimer.h"
#include "../../common/NativeHandles.h"
#include "../FeatureApi.h"

namespace {
constexpr MenuAction commands[]{
    {IDC_CAPTURE_NOW, L"立即截图", [](FeatureHost&) { CaptureTimer::QueueCapture(); }, L"立即截图"},
    {PauseCommand, L"暂停定时截图", [](FeatureHost&) { CaptureTimer::TogglePause(); }},
    {IDC_CAPTURE_SETTINGS, L"设置保存目录和文件名…", [](FeatureHost& app) { app.ShowSettings(CapturePage); }, L"截图设置"},
    {CaptureResourcesCommand, L"截图资源占用", [](FeatureHost& app) { SendMessageW(app.Window(), WM_COMMAND, IDC_RESOURCES, 0); }},
    {IDC_CAPTURE_FOLDER, L"打开截图目录", [](FeatureHost&) { CaptureTimer::OpenFolder(); }},
};
void Menu(HMENU menu) {
    NativeHandles::Unique<HMENU, DestroyMenu> sub(CreatePopupMenu());
    if (!sub)
        return;
    AppendMenuW(sub, MF_STRING | MF_DISABLED, 0, CaptureTimer::MenuStatus().c_str());
    AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    for (auto& action : commands)
        AppendMenuW(sub, MF_STRING, action.id, action.title);
    if (CaptureTimer::IsPaused())
        CheckMenuItem(sub, PauseCommand, MF_BYCOMMAND | MF_CHECKED);
    if (GetMenuState(menu, IDC_RESOURCES, MF_BYCOMMAND) == (UINT)-1)
        DeleteMenu(sub, CaptureResourcesCommand, MF_BYCOMMAND);
    if (AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(static_cast<HMENU>(sub)), L"定时截图"))
        sub.Release();
}
void Configure(FeatureHost& app, const Config::Node& options, bool start) {
    if (start)
        CaptureTimer::Initialize(app.Window(), app.Root(), options);
    else
        CaptureTimer::ReloadPreferences(options);
}
std::optional<LRESULT> Message(FeatureHost& app, UINT msg, WPARAM w, LPARAM) {
    switch (msg) {
    case WM_TIMER:
        if (w != CaptureTimer::IntegratedTimer)
            return {};
        if (app.Running())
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
        app.RefreshStatus();
        if (!app.Running())
            PostMessageW(app.Window(), StopApp, 0, 0);
        return 0;
    }
    return {};
}
} // namespace
static const CaptureApi settings{CaptureTimer::GetPreferences, CaptureTimer::StagePreferences, CaptureTimer::ApplyPreferences,
                                 CaptureTimer::StatusText, CaptureTimer::PeakPrivateWorkingSet};
extern const Plugin     CapturePlugin{
    .id          = PluginId::Capture,
    .actions     = commands,
    .menu        = Menu,
    .configure   = Configure,
    .stop        = CaptureTimer::Shutdown,
    .message     = Message,
    .busy        = CaptureTimer::IsBusy,
    .prepareStop = CaptureTimer::PrepareStop,
    .capture     = &settings,
};
