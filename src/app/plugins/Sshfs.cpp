#include "../../common/Win32.h"

#include "../Application.h"

namespace {
void Stop(Application& app) {
    app.watch.Stop();
}
} // namespace
const Plugin SshfsPlugin{
    .id    = PluginId::Sshfs,
    .key   = L"SSHFS",
    .title = L"SSHFS 自动恢复",
    .menu =
        [](const Application& app, HMENU menu) {
            if (app.watch.Configured())
                AppendMenuW(menu, MF_STRING, PauseWatchCommand, app.watch.Active() ? L"暂停 SSHFS 自动恢复" : L"继续 SSHFS 自动恢复");
        },
    .command =
        [](Application& app, UINT id) {
            if (id != PauseWatchCommand || !app.watch.Configured())
                return false;
            if (app.watch.Active())
                app.watch.Stop();
            else
                app.watch.Configure(TraySupport::ReadText(app.tray.ini));
            return true;
        },
    .configurationHint = L"请先在 groups.ini 的 [SSHFS] 中填写 Drive 盘符和 Remote 密钥映射路径。",
    .configured        = [](const std::wstring& text) { return !SshfsTarget::Parse(text).drive.empty(); },
    .configure         = [](Application& app, const std::wstring& text, bool) { app.watch.Configure(text); },
    .stop              = Stop,
    .message           = [](Application& app, UINT msg, WPARAM w, LPARAM) -> std::optional<LRESULT> {
        if (msg == WM_QUERYENDSESSION && !app.plugins.Busy()) {
            app.resumeWatch = app.watch.Active();
            app.watch.Stop();
        }
        if (msg == WM_ENDSESSION && !w && app.resumeWatch) {
            app.resumeWatch = false;
            app.watch.Configure(TraySupport::ReadText(app.tray.ini));
        }
        return {};
    },
    .prepareStop = Stop,
    .helper      = [](const std::wstring& args, const std::wstring& config) -> std::optional<int> {
        if (!args.starts_with(L"--sshfs-"))
            return {};
        return SshfsWatch::Helper(args, config);
    },
};
