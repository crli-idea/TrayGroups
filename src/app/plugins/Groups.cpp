#include "../../common/Win32.h"

#include "../Application.h"

static constexpr int ReFoldChecks = 6;
static bool          Forward(Application& app, const TrayItem& identity, int action, POINT pos) {
    auto [ok, anchored] = app.tray.SendClick(identity, action, pos);
    bool refold         = ok && app.tray.rules.config.foldIcons && app.window;
    if (refold && SetTimer(app.window, ReFoldTimer, app.tray.openedOverflow ? 80 : 250, nullptr))
        app.refoldAttempts = ReFoldChecks;
    else if (refold || anchored) {
        app.tray.CloseClickOverflow();
        app.tray.Refresh();
    }
    return ok;
}
static void CheckAfterClick(Application& app) {
    if (app.refoldAttempts <= 0)
        return;
    if (app.tray.openedOverflow) {
        app.tray.CloseClickOverflow();
        SetTimer(app.window, ReFoldTimer, 250, nullptr);
    }
    // 首次收回临时显示的图标，即使设置窗口仍开着。后续检查避开正在编辑的窗口。
    if (app.refoldAttempts == ReFoldChecks || (!app.panel.window && !app.sheet.window && (app.refoldAttempts == 1 || app.tray.NeedsReFoldScan())))
        app.tray.Refresh();
    if (--app.refoldAttempts <= 0)
        KillTimer(app.window, ReFoldTimer);
}
static void Show(Application& app) {
    app.panel.Close();
    app.tray.Refresh();
    app.OpenTrayPanel(PanelAnchor());
}
static const GroupApi actions{Forward, CheckAfterClick, Show};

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

static constexpr MenuAction commands[]{
    {IDC_RESTORE_ALL, L"恢复本程序隐藏的全部图标", [](Application& app) { app.RestoreAllOwnedIcons(); }},
};
const Plugin GroupsPlugin{
    .id      = PluginId::Groups,
    .key     = L"Groups",
    .menu    = PluginMenu<commands>::Append,
    .command = PluginMenu<commands>::Dispatch,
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
    .groups = &actions,
};
