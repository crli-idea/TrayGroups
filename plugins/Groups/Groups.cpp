#include "../../src/app/FeatureApi.h"
#include "../../src/common/AppPaths.h"
#include "../../src/common/tg/win32/Controls.h"
#include "GroupApi.h"
#include "TrayCli.h"
#include "TrayInspector.h"
#include "TrayList.h"
#include "TrayPopup.h"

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
static HIMAGELIST Populate(GroupEditor edit, HWND list, std::vector<TrayItem>* sample) {
    auto& [session, draft, icons, rows] = edit;
    auto scan                           = sample ? std::move(*sample) : session.ScanIcons(true);
    session.Match(draft, scan);
    auto model = TrayPanel::Build(std::move(scan), draft.config);
    icons      = std::move(model.icons);
    rows       = std::move(model.rows);
    ListView_SetImageList(list, nullptr, LVSIL_SMALL);
    // 系统列表按图像高度排版。将图标居中画入带留白的行，避免相邻图标贴在一起。
    int                  cell = tg::win32::Scale(list, 20), size = tg::win32::Scale(list, 16);
    UiStyle::IconPainter painter(cell, size);
    auto                 images = ImageList_Create(cell, cell, ILC_COLOR24, (int)icons.size() + 1, 4);
    ListView_SetImageList(list, images, LVSIL_SMALL);
    for (size_t n = 0; n < icons.size(); n++) {
        auto& icon = icons[n];
        tg::win32::Insert(list, (int)n, TrayPanel::FriendlyIconName(icon), painter.Add(images, icon));
    }
    return images;
}
static TrayIdentity::EditResult Assign(GroupEditor edit, TrayIdentity::Scope kind, const std::wstring& group, const std::vector<int>& selected) {
    auto& [session, draft, icons, rows] = edit;
    auto live                           = kind == TrayIdentity::Scope::Icon && !selected.empty() ? session.ScanIcons(false) : std::vector<TrayItem>{};
    auto result                         = draft.Assign(kind, group, selected, icons, live);
    if (result == TrayIdentity::EditResult::Applied) {
        session.Match(draft, icons);
        rows.clear();
        for (const auto& icon : icons)
            rows.push_back(TrayPanel::Decide(icon, draft.config));
    }
    return result;
}
static void Details(GroupEditor edit, HWND window, int row) {
    auto& [session, draft, icons, rows] = edit;
    if ((size_t)row < icons.size()) {
        auto live    = session.ScanIcons(false);
        auto preview = draft;
        session.Match(preview, live);
        for (auto& item : live)
            if (TrayIdentity::SameRuntime(item, icons[row])) {
                TrayPanel::ApplyHint(item, draft.config);
                return TrayInspector::ShowIcon(window, item, draft.config.iconMatch, draft.config.foldIcons);
            }
    }
    MessageBoxW(window, row < 0 ? L"请先选择一个图标。" : L"图标已退出或重建，请重新打开设置刷新列表。", L"图标详情", MB_ICONINFORMATION);
}
static bool Manage(GroupEditor edit, HWND window) {
    return TrayInspector::ManageRules(window, edit.draft, [&] { return edit.session.ScanIcons(false); });
}
static void Open(TraySession& tray, PanelWindow& panel, HWND owner, POINT position) {
    tg::win32::Register(PopupClass, PopupProc, (HICON)GetClassLongPtrW(owner, GCLP_HICON), CS_DBLCLKS | CS_DROPSHADOW, COLOR_BTNFACE);
    panel.folding = tray.rules.config.foldIcons;
    panel.Open(owner, position, tray.rules.config.panel, tray.PreparePanel());
}
static bool Restore(TraySession& tray, bool retry) {
    if (retry)
        return tray.RetryRestore();
    bool ok = tray.RestoreHidden();
    if (tray.recovery.Pending() && tray.phase == TraySession::Phase::Running)
        tray.EnsureRecoveryGuard();
    return ok;
}
static int Command(TraySession& tray, const std::wstring& args, HWND existing) {
    if (args.starts_with(L"--recovery-watch "))
        return tray.RunRecoveryWatch(args.substr(17));
    // 只读快照不执行刷新、折叠或恢复。
    if (GetFileAttributesW(AppPaths::Data(tray.root).c_str()) != INVALID_FILE_ATTRIBUTES &&
        !ReadRecoveryFile(tray.recovery.path, tray.recovery.records)) {
        TrayCli::Output("Cannot read restore-icons.ini\r\n", STD_ERROR_HANDLE);
        return 2;
    }
    return TrayCli::Output(TrayCli::Report(tray.ReadTray(false, TrayOwner((ULONG_PTR)existing)), tray.rules.config, args == L"--panel"));
}
static const GroupApi actions{[](TraySession& tray, bool restore) { tray.Refresh(restore); },
                              Open,
                              [](TraySession& tray) { tray.CloseClickOverflow(); },
                              Restore,
                              Command,
                              Populate,
                              Assign,
                              Details,
                              Manage,
                              UiStyle::SetIconTip,
                              Forward,
                              CheckAfterClick};

static constexpr MenuAction commands[]{
    {IDC_RESTORE_ALL, L"恢复本程序隐藏的全部图标", [](FeatureHost& app) { SendMessageW(app.Window(), RestoreAllApp, 0, 0); }, L"恢复全部"},
};
extern const Plugin GroupsPlugin{.id      = PluginId::Groups,
                                 .actions = commands,
                                 .stop    = [] { UnregisterClassW(PopupClass, GetModuleHandleW(nullptr)); },
                                 .groups  = &actions};
