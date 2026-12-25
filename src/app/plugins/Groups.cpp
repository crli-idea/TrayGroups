#include "../../common/Win32.h"

#include "../Application.h"

static constexpr int ReFoldChecks = 6;
bool                 Application::Forward(const TrayItem& identity, int action, POINT pos) {
    if (!plugins.Has(PluginId::Groups))
        return false;
    auto [ok, anchored] = tray.SendClick(identity, action, pos);
    bool refold         = ok && tray.rules.config.foldIcons && window;
    if (refold && SetTimer(window, ReFoldTimer, tray.openedOverflow ? 80 : 250, nullptr))
        refoldAttempts = ReFoldChecks;
    else if (refold || anchored) {
        tray.CloseClickOverflow();
        tray.Refresh();
    }
    return ok;
}
void Application::CheckAfterClick() {
    if (!plugins.Has(PluginId::Groups) || refoldAttempts <= 0)
        return;
    if (tray.openedOverflow) {
        tray.CloseClickOverflow();
        SetTimer(window, ReFoldTimer, 250, nullptr);
    }
    // 首次收回临时显示的图标，即使设置窗口仍开着。后续检查避开正在编辑的窗口。
    if (refoldAttempts == ReFoldChecks || (!panel.window && !sheet.window && (refoldAttempts == 1 || tray.NeedsReFoldScan())))
        tray.Refresh();
    if (--refoldAttempts <= 0)
        KillTimer(window, ReFoldTimer);
}
void Application::OpenTrayPanel(POINT position) {
    if (!plugins.Has(PluginId::Groups))
        return;
    panel.activate = [this](const TrayItem& item, int action, POINT point) { Forward(item, action, point); };
    plugins.PopulatePanel(panel);
    panel.folding = tray.rules.config.foldIcons;
    panel.Open(window, position, tray.rules.config.panel, tray.PreparePanel());
    if (!panel.window)
        tray.LogError(L"无法打开分组面板");
}
void Application::ShowGroups() {
    if (!plugins.Has(PluginId::Groups)) {
        ShowSettings();
        return;
    }
    panel.Close();
    tray.Refresh();
    OpenTrayPanel();
}

namespace {
void DisableGroups(Application& app) {
    if (app.tray.phase != TraySession::Phase::Running)
        return;
    app.CancelRefold();
    // Disabling the plugin must preserve the user's folding preference.
    app.tray.restoreAttempts = 0;
    app.ContinueRestoring();
    app.tray.icons.clear();
}
} // namespace

const Plugin GroupsPlugin{
    .id    = PluginId::Groups,
    .key   = L"Groups",
    .title = L"图标分组与隐藏",
    .menu  = [](const Application&, HMENU menu) { AppendMenuW(menu, MF_STRING, IDC_RESTORE_ALL, L"恢复本程序隐藏的全部图标"); },
    .command =
        [](Application& app, UINT id) {
            if (id != IDC_RESTORE_ALL)
                return false;
            app.RestoreAllOwnedIcons();
            return true;
        },
    .configure =
        [](Application& app, const std::wstring&, bool start) {
            if (!start || app.tray.recovery.Complete())
                app.tray.Refresh(!start && !app.tray.rules.config.foldIcons);
        },
    .stop = DisableGroups,
    .panel =
        [](PanelWindow& panel, const PluginSet& enabled) {
            if (enabled.Has(PluginId::Capture))
                panel.buttons.emplace_back(IDC_RESTORE_ALL, L"恢复全部");
        },
};
