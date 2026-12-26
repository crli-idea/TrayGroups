#include "../FeatureApi.h"
#include "../SshfsWatch.h"

namespace {
SshfsWatch watch;
bool       resumeWatch{};
void       Stop() {
    watch.Stop();
}
constexpr MenuAction commands[]{
    {PauseWatchCommand, L"暂停 SSHFS 自动恢复", [](FeatureHost& app) { watch.Active() ? Stop() : watch.Resume(app.Window()); }},
};
} // namespace
extern const Plugin SshfsPlugin{
    .id       = PluginId::Sshfs,
    .validate = [](const Config::Node& options) -> const wchar_t* {
        return SshfsSelection::Parse(options) ? nullptr : L"Drive 和 Remote 均留空可自动发现，或同时填写盘符与 SSHFS 密钥映射。";
    },
    .actions = commands,
    .menu    = [](HMENU menu) { AppendMenuW(menu, MF_STRING, PauseWatchCommand, watch.Active() ? commands[0].title : L"继续 SSHFS 自动恢复"); },
    .start   = [](FeatureHost& app, const Config::Node& options) { watch.Configure(app.Window(), options); },
    .reload =
        [](FeatureHost& app, const Config::Node& options) {
            if (!watch.Matches(options))
                watch.Configure(app.Window(), options);
        },
    .message = [](FeatureHost& app, UINT msg, WPARAM w, LPARAM) -> std::optional<LRESULT> {
        if (msg == WM_TIMER && w == SshfsWatch::ScanTimer) {
            watch.Scan();
            return 0;
        }
        if (msg == WM_QUERYENDSESSION && !app.PluginBusy()) {
            resumeWatch = watch.Active();
            watch.Stop();
        }
        if (msg == WM_ENDSESSION && !w && resumeWatch) {
            resumeWatch = false;
            watch.Resume(app.Window());
        }
        return {};
    },
    .prepareStop = Stop,
    .helper      = SshfsWatch::Helper,
};
