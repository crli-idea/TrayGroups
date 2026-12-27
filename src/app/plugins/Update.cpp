#include "../../common/Win32.h"
#include "../../update/UpdateHost.h"
#include "../FeatureApi.h"

static void CheckForUpdates(FeatureHost& app) {
    HWND owner = app.Settings() ? app.Settings() : app.Window();
    if (Update::Running()) {
        MessageBoxW(owner, L"更新窗口已打开，请完成当前检查。", L"TrayGroups", MB_ICONINFORMATION);
    } else if (app.Running() && !Update::Start(app.Root())) {
        MessageBoxW(owner, L"无法启动程序目录中的 update.exe。", L"TrayGroups", MB_ICONWARNING);
    }
}

static constexpr MenuAction commands[]{
    {IDC_CHECK_UPDATE, L"检查更新…", CheckForUpdates},
};
extern const Plugin UpdatePlugin{
    .id      = PluginId::Update,
    .actions = commands,
    .message = [](FeatureHost& app, UINT msg, WPARAM w, LPARAM) -> std::optional<LRESULT> {
        if (msg != Update::RequestExit)
            return {};
        return Update::Running() && w == Update::childId ? app.RequestExit() : 0;
    },
    .preventUnload = Update::Running,
};
