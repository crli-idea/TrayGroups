#include "../FeatureApi.h"
#include "../GroupApi.h"
static constexpr int ReFoldChecks = 6;
static bool          Forward(GroupContext app, const TrayItem& identity, int action, POINT pos) {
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
static void CheckAfterClick(GroupContext app) {
    if (app.refoldAttempts <= 0)
        return;
    if (app.tray.openedOverflow) {
        app.tray.CloseClickOverflow();
        SetTimer(app.window, ReFoldTimer, 250, nullptr);
    }
    // 首次收回临时显示的图标，即使设置窗口仍开着。后续检查避开正在编辑的窗口。
    if (app.refoldAttempts == ReFoldChecks || (!app.editing && (app.refoldAttempts == 1 || app.tray.NeedsReFoldScan())))
        app.tray.Refresh();
    if (--app.refoldAttempts <= 0)
        KillTimer(app.window, ReFoldTimer);
}
static void Configure(TraySession& tray, bool start) {
    if (!start || tray.recovery.Complete())
        tray.Refresh(!start && !tray.rules.config.foldIcons);
}
static const GroupApi       actions{Forward, CheckAfterClick, Configure};
static constexpr MenuAction commands[]{
    {IDC_RESTORE_ALL, L"恢复本程序隐藏的全部图标", [](FeatureHost& app) { SendMessageW(app.Window(), RestoreAllApp, 0, 0); }, L"恢复全部"},
};
extern const Plugin GroupsPlugin{.id = PluginId::Groups, .actions = commands, .groups = &actions};
