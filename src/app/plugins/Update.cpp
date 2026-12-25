#include "../../common/Win32.h"

#include "../../update/UpdateHost.h"
#include "../Application.h"

static void CheckForUpdates(Application& app) {
    HWND owner = app.sheet.window ? app.sheet.window : app.window;
    if (Update::Running()) {
        MessageBoxW(owner, L"更新窗口已打开，请完成当前检查。", L"TrayGroups", MB_ICONINFORMATION);
    } else if (app.tray.phase == TraySession::Phase::Running && !Update::Start(app.tray.root)) {
        MessageBoxW(owner, L"无法启动更新器，请检查程序目录的写入权限。", L"TrayGroups", MB_ICONWARNING);
    }
}

static constexpr MenuAction commands[]{
    {IDC_CHECK_UPDATE, L"检查更新…", CheckForUpdates},
};
const Plugin UpdatePlugin{
    .id      = PluginId::Update,
    .key     = L"Update",
    .menu    = PluginMenu<commands>::Append,
    .command = PluginMenu<commands>::Dispatch,
    .message = [](Application& app, UINT msg, WPARAM w, LPARAM) -> std::optional<LRESULT> {
        if (msg != Update::RequestExit)
            return {};
        if (!Update::Running() || w != Update::childId || app.tray.phase != TraySession::Phase::Running || app.sheet.HasChanges())
            return 0;
        auto guard = app.tray.recovery.guard ? GetProcessId(app.tray.recovery.guard) : 0;
        return PostMessageW(app.window, StopApp, 0, 0) ? (guard ? guard : Update::NoGuard) : 0;
    },
    .preventUnload = Update::Running,
};
