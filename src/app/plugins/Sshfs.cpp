#include "../FeatureApi.h"
#include "../SshfsWatch.h"

namespace {
SshfsWatch watch;
bool       resumeWatch{};
void       Stop() {
    watch.Stop();
}
void Reload(FeatureHost& app) {
    watch.Configure(app.Window(), TraySupport::ReadText(PortableIni::Path(app.Root())));
}
constexpr MenuAction commands[]{
    {PauseWatchCommand, L"暂停 SSHFS 自动恢复", [](FeatureHost& app) { watch.Active() ? Stop() : Reload(app); }},
};
} // namespace
extern const Plugin SshfsPlugin{
    .id       = PluginId::Sshfs,
    .validate = [](const std::wstring& text) -> const wchar_t* {
        return SshfsSelection::Parse(text) ? nullptr : L"Drive 和 Remote 均留空可自动发现，或同时填写盘符与 SSHFS 密钥映射。";
    },
    .actions   = commands,
    .menu      = [](HMENU menu) { AppendMenuW(menu, MF_STRING, PauseWatchCommand, watch.Active() ? commands[0].title : L"继续 SSHFS 自动恢复"); },
    .configure = [](FeatureHost& app, const std::wstring& text, bool) { watch.Configure(app.Window(), text); },
    .stop      = Stop,
    .message   = [](FeatureHost& app, UINT msg, WPARAM w, LPARAM) -> std::optional<LRESULT> {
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
            Reload(app);
        }
        return {};
    },
    .prepareStop = Stop,
    .helper      = SshfsWatch::Helper,
};
