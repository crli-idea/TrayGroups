#include "../../common/Win32.h"

#include "../Application.h"
#include "../SshfsWatch.h"

namespace {
SshfsWatch watch;
bool       resumeWatch{};
void       Stop(Application&) {
    watch.Stop();
}
} // namespace
const Plugin SshfsPlugin{
    .id  = PluginId::Sshfs,
    .key = L"SSHFS",
    .menu =
        [](const Application& app, HMENU menu) {
            if (watch.Configured())
                AppendMenuW(menu, MF_STRING, PauseWatchCommand, watch.Active() ? L"暂停 SSHFS 自动恢复" : L"继续 SSHFS 自动恢复");
        },
    .command =
        [](Application& app, UINT id) {
            if (id != PauseWatchCommand || !watch.Configured())
                return false;
            if (watch.Active())
                watch.Stop();
            else
                watch.Configure(TraySupport::ReadText(app.tray.ini));
            return true;
        },
    .configure = [](Application& app, const std::wstring& text, bool) { watch.Configure(text); },
    .stop      = Stop,
    .message   = [](Application& app, UINT msg, WPARAM w, LPARAM) -> std::optional<LRESULT> {
        if (msg == WM_QUERYENDSESSION && !app.PluginBusy()) {
            resumeWatch = watch.Active();
            watch.Stop();
        }
        if (msg == WM_ENDSESSION && !w && resumeWatch) {
            resumeWatch = false;
            watch.Configure(TraySupport::ReadText(app.tray.ini));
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
