#include "../common/Win32.h"

#include "../common/AppVersion.h"
#include "../common/DebugLog.h"
#include "../ui/TrayInspector.h"
#include "../ui/TrayList.h"
#include "../ui/WallpaperPage.h"
#include "Dialogs.h"
#include <windowsx.h>

using namespace TrayIdentity;
using namespace TraySupport;
using TrayConfig::MatchModes;
static constexpr int templates[] = {IDD_GROUPS, IDD_APPEARANCE, IDD_CAPTURE, IDD_ADVANCED, IDD_WALLPAPER, IDD_ABOUT};
static_assert(std::size(templates) == SettingsPageCount);
void SettingsWindow::RememberPosition() const {
    RECT r;
    if (!IsIconic(window) && GetWindowRect(window, &r) && !session->rules.config.SaveWindowPosition(session->profilePath, r.left, r.top))
        session->LogError(L"无法保存设置窗口位置");
}

void SettingsWindow::ShowAssignments() {
    size_t folded = 0, pending = 0;
    for (size_t n = 0; n < edit.rows.size(); ++n) {
        const auto& row = edit.rows[n];
        folded += row.Shown();
        pending += row.status == TrayPanel::Status::Pending;
        ListView_SetItemText(list, n, 1, (LPWSTR)(row.group.empty() ? L"—" : row.group.c_str()));
        ListView_SetItemText(list, n, 2, (LPWSTR)row.label);
    }
    summary = L"托盘图标 " + std::to_wstring(edit.rows.size()) + L"    T 面板 " + std::to_wstring(folded);
    if (pending)
        summary += L"    待确认 " + std::to_wstring(pending);
    SetDlgItemTextW(pages[GroupsPage], IDC_UI_SUBTITLE, summary.c_str());
}
// 设置列表只更新当前草稿。详情与规则对话框自行预览，取消后不影响上层。
void SettingsWindow::Fill(std::vector<TrayItem> scan) {
    filling = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    edit.Populate(*session, std::move(scan));
    ListView_SetImageList(list, nullptr, LVSIL_SMALL);
    // 系统列表按图像高度排版。将图标居中画入带留白的行，避免相邻图标贴在一起。
    int                  cell = UiStyle::Scale(list, 20), size = UiStyle::Scale(list, 16);
    UiStyle::IconPainter painter(cell, size);
    images = ImageList_Create(cell, cell, ILC_COLOR24, (int)edit.icons.size() + 1, 4);
    ListView_SetImageList(list, images, LVSIL_SMALL);
    for (size_t n = 0; n < edit.icons.size(); n++) {
        auto& icon = edit.icons[n];
        UiStyle::Insert(list, (int)n, TrayPanel::FriendlyIconName(icon), painter.Add(images, icon));
    }
    ShowAssignments();
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    ComboBox_ResetContent(group);
    for (const auto& name : edit.draft.config.GroupNames())
        ComboBox_AddString(group, name.c_str());
    ComboBox_SetCurSel(match, std::ranges::find(MatchModes, edit.draft.config.iconMatch) - MatchModes);
    Button_SetCheck(fold, edit.draft.config.foldIcons);
    SetWindowTextW(group, L"");
    editing = false;
    filling = false;
}
bool SettingsWindow::ApplyGroupEdit(bool ungroup) {
    if (!pages[GroupsPage])
        return true;
    auto index                  = ComboBox_GetCurSel(match);
    edit.draft.config.iconMatch = MatchModes[(size_t)index < std::size(MatchModes) ? index : 0];
    if (!editing && !ungroup)
        return true;
    std::vector<int> selected;
    for (int row = -1; (row = ListView_GetNextItem(list, row, LVNI_SELECTED)) != -1;)
        selected.push_back(row);
    int  scopeIndex = ComboBox_GetCurSel(scope);
    auto kind       = scopeIndex == 1 ? Scope::Path : scopeIndex == 2 ? Scope::Program : Scope::Icon;
    auto result     = edit.Assign(*session, kind, ungroup ? L"" : Trim(WindowText(group)), selected);
    if (result != EditResult::Applied) {
        const wchar_t* message = result == EditResult::MissingPath ? L"无法读取程序路径，请选择其他范围。"
                                 : result == EditResult::Changed   ? L"图标已变化，请重新打开设置后再选。"
                                                                   : L"无法区分图标，请更换识别方式或范围。";
        Select(GroupsPage);
        SetDlgItemTextW(pages[GroupsPage], IDC_UI_SUBTITLE, message);
        return false;
    }
    ShowAssignments();
    editing = false;
    return true;
}
// 双向绑定非分组字段。打开、重载和应用只维护一份控件、范围与配置字段的映射。
bool SettingsWindow::SyncOptions(bool reading) {
    auto& panel   = edit.draft.config.panel;
    auto& capture = edit.capture;
    auto  number  = [&](int page, int id, auto& field, TrayConfig::Range range) {
        HWND parent = pages[page];
        if (!parent)
            return true;
        if (!reading)
            return SetDlgItemInt(parent, id, field, FALSE) != FALSE;
        BOOL valid = FALSE;
        UINT n     = GetDlgItemInt(parent, id, &valid, FALSE);
        if (valid && n >= (UINT)range.min && n <= (UINT)range.max) {
            field = n;
            return true;
        }
        Select(page);
        SetFocus(GetDlgItem(parent, id));
        MessageBoxW(window, L"请输入说明范围内的整数。", L"数值无效", MB_ICONWARNING);
        return false;
    };
    if (auto appearance = pages[AppearancePage]) {
        for (auto [id, value] : {std::pair{IDC_PANEL_NAMES, &panel.showNames}, {IDC_PANEL_CAPTURE, &panel.showCapture}}) {
            if (id == IDC_PANEL_CAPTURE && !pages[CapturePage])
                continue;
            if (reading)
                *value = IsDlgButtonChecked(appearance, id) == BST_CHECKED;
            else
                CheckDlgButton(appearance, id, *value);
        }
    }
    if (auto page = pages[CapturePage]) {
        for (auto [id, value] : {std::pair{IDC_CAPTURE_DIRECTORY, &capture.directory}, {IDC_CAPTURE_FORMAT, &capture.format}})
            if (reading)
                *value = Trim(WindowText(GetDlgItem(page, id)));
            else
                SetDlgItemTextW(page, id, value->c_str());
    }
    using TrayConfig::Panel;
    return number(AppearancePage, IDC_PANEL_WIDTH, panel.width, Panel::Width) &&
           number(AppearancePage, IDC_PANEL_ICON_SIZE, panel.iconSize, Panel::IconSize) &&
           number(AppearancePage, IDC_PANEL_COLUMNS, panel.columns, Panel::Columns) &&
           number(CapturePage, IDC_CAPTURE_INTERVAL, capture.intervalMinutes, {1, 1440});
}
bool SettingsWindow::Apply(bool closing) {
    if (!ApplyGroupEdit() || !SyncOptions(true))
        return false;
    if (fold)
        edit.draft.config.foldIcons = Button_GetCheck(fold) == BST_CHECKED;
    std::wstring error;
    using Result = SettingsDraft::Result;
    auto result  = edit.Apply(session->rules, DebugLog::enabled.load(), session->profilePath, session->root, error);
    if (result == Result::InvalidCapture || result == Result::SaveFailed) {
        bool capture = result == Result::InvalidCapture;
        if (capture)
            Select(CapturePage);
        MessageBoxW(window, error.c_str(), capture ? L"截图设置无效" : L"未能应用设置", capture ? MB_ICONWARNING : MB_ICONERROR);
        return false;
    }
    if (result == Result::RefreshTray) {
        session->Refresh(!session->rules.config.foldIcons);
        edit.draft = session->rules;
        if (!closing)
            Fill(session->ScanIcons(true));
    }
    return true;
}
void SettingsWindow::ShowSelectedIcon() {
    int         row    = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    auto        icon   = edit.Inspect(*session, row);
    const auto& config = edit.draft.config;
    if (icon)
        TrayInspector::ShowIcon(window, *icon, config.iconMatch, config.foldIcons);
    else
        MessageBoxW(window, row < 0 ? L"请先选择一个图标。" : L"图标已退出或重建，请重新打开设置刷新列表。", L"图标详情", MB_ICONINFORMATION);
}
// 控件只通知所属属性页。外层窗口只处理关闭、位置及状态刷新。
INT_PTR CALLBACK SettingsWindow::PageProc(HWND page, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        auto& spec = *(PROPSHEETPAGEW*)l;
        SetWindowLongPtrW(page, GWLP_USERDATA, spec.lParam);
        auto tab = std::ranges::find(templates, LOWORD(spec.pszTemplate));
        if (tab == std::end(templates))
            return FALSE;
        ((SettingsWindow*)spec.lParam)->pages[tab - templates] = page;
        EnableThemeDialogTexture(page, ETDT_ENABLETAB);
        return TRUE;
    }
    auto* state = (SettingsWindow*)GetWindowLongPtrW(page, GWLP_USERDATA);
    if (!state)
        return FALSE;
    bool wallpaper = page == state->pages[MonitorsPage];
    if (message == WM_DESTROY && wallpaper)
        state->edit.plugins.Wallpaper()->destroy(page);
    if (message == WM_COMMAND) {
        if (!wallpaper)
            return state->Command(page, w);
        Config::Node profile;
        if (LOWORD(w) == IDC_WALL_DEFAULT)
            Config::Read(state->session->profilePath, profile);
        return state->edit.plugins.Wallpaper()->command(page, w, profile.Plugin(L"wallpaper"));
    }
    if (message != WM_NOTIFY)
        return FALSE;
    const auto& header = *(NMHDR*)l;
    if (header.code == PSN_SETACTIVE && wallpaper)
        state->edit.plugins.Wallpaper()->initialize(page, state->session->root, state->edit.wallpaper);
    // 所有页面共用一次提交，其他页交给系统默认处理。
    if (header.code == PSN_APPLY && page == state->pages[state->firstPage]) {
        bool ok = state->Apply(((PSHNOTIFY*)l)->lParam != 0);
        SetWindowLongPtrW(page, DWLP_MSGRESULT, ok ? PSNRET_NOERROR : PSNRET_INVALID_NOCHANGEPAGE);
        return TRUE;
    }
    if (header.hwndFrom != state->list)
        return FALSE;
    if (header.code == LVN_GETINFOTIPW)
        UiStyle::SetIconTip(l, state->edit.icons, true);
    else if (header.code == LVN_ITEMCHANGED && !state->filling && !state->editing) {
        auto& change = *(NMLISTVIEW*)l;
        if ((change.uChanged & LVIF_STATE) && !(change.uOldState & LVIS_SELECTED) && (change.uNewState & LVIS_SELECTED) &&
            (size_t)change.iItem < state->edit.rows.size()) {
            SetDlgItemTextW(page, IDC_UI_SUBTITLE, state->summary.c_str());
            SetWindowTextW(state->group, state->edit.rows[change.iItem].group.c_str());
        }
    } else
        return FALSE;
    return TRUE;
}
INT_PTR SettingsWindow::Command(HWND page, WPARAM w) {
    if (filling)
        return FALSE;
    // 按控件和通知组合分派，焦点改变不会标记为编辑。
    switch (w) {
    case IDC_ICON_DETAILS:
        ShowSelectedIcon();
        return TRUE;
    case IDC_FEATURE_MENU:
        PostMessageW(host, WM_COMMAND, IDC_FEATURE_MENU, 0);
        return TRUE;
    case IDC_CHECK_UPDATE:
    case IDC_RESOURCES:
    case IDC_RESTORE_ALL:
    case IDC_CAPTURE_NOW:
    case IDC_CAPTURE_FOLDER:
        SendMessageW(host, WM_COMMAND, w, 0);
        return TRUE;
    case IDC_MANAGE_RULES:
        if (!ApplyGroupEdit() || !TrayInspector::ManageRules(window, edit.draft, [this] { return session->ScanIcons(false); }))
            return TRUE;
        Fill(session->ScanIcons(true));
        break;
    case MAKEWPARAM(IDC_GROUP, CBN_SELCHANGE):
        // CBN_SELCHANGE 在编辑框文字更新前到达，让系统同步当前选中项。
        ComboBox_SetCurSel(group, ComboBox_GetCurSel(group));
        [[fallthrough]];
    case MAKEWPARAM(IDC_GROUP, CBN_EDITCHANGE):
        editing = true;
        break;
    case IDC_UNGROUP:
        if (!ApplyGroupEdit(true))
            return TRUE;
        SetWindowTextW(group, L"");
        break;
    case MAKEWPARAM(IDC_SCOPE, CBN_SELCHANGE):
    case MAKEWPARAM(IDC_MATCH, CBN_SELCHANGE):
    case IDC_FOLD:
    case IDC_PANEL_NAMES:
    case IDC_PANEL_CAPTURE:
        break;
    default:
        if (HIWORD(w) != EN_CHANGE)
            return FALSE;
    }
    PropSheet_Changed(window, page);
    return TRUE;
}
LRESULT CALLBACK SettingsWindow::SheetProc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    auto& sheet = *(SettingsWindow*)data;
    // 这些页面没有取消确认；关闭与取消均丢弃草稿并立即释放无模式窗口。
    if (message == WM_CLOSE || (message == WM_SYSCOMMAND && (w & 0xfff0) == SC_CLOSE) || (message == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        DestroyWindow(window);
        return 0;
    }
    if (message == WM_TIMER && w == 1 && IsWindowVisible(sheet.pages[CapturePage])) {
        SetDlgItemTextW(sheet.pages[CapturePage], IDC_CAPTURE_STATUS, sheet.edit.plugins.Capture()->status(false).c_str());
        return 0;
    }
    if (message == WM_DISPLAYCHANGE && sheet.pages[MonitorsPage])
        sheet.edit.plugins.Wallpaper()->refresh(sheet.pages[MonitorsPage]);
    if (message == WM_EXITSIZEMOVE || message == WM_NCDESTROY)
        sheet.RememberPosition();
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(window, SheetProc, id);
    auto result = DefSubclassProc(window, message, w, l);
    if (message == WM_NCDESTROY)
        sheet = {};
    else if (message == WM_COMMAND && LOWORD(w) == IDOK)
        sheet.CloseIfFinished();
    return result;
}
// 确定按钮和键盘预处理都可能结束无模式属性页，宿主负责销毁窗口。
void SettingsWindow::CloseIfFinished() {
    if (window && !filling && !PropSheet_GetCurrentPageHwnd(window))
        DestroyWindow(window);
}
bool SettingsWindow::Process(MSG& message) {
    if (!window)
        return false;
    bool handled = PropSheet_IsDialogMessage(window, &message) != FALSE;
    CloseIfFinished();
    return handled;
}
RECT SettingsWindow::Placement() const {
    RECT bounds{};
    GetWindowRect(window, &bounds);
    int         width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    const auto& position = edit.draft.config.position;
    auto [x, y]          = position.value_or(TrayConfig::WindowPosition{});
    RECT        desired{x, y, x + width, y + height};
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&desired, MONITOR_DEFAULTTONEAREST), &monitor);
    auto work = monitor.rcWork;
    return UiStyle::FitToWorkArea(work, position ? x : work.left + 40, position ? y : work.top + 40, width, height);
}
void SettingsWindow::Reload(bool restoreOnly) {
    if (!window)
        return;
    if (restoreOnly) {
        edit.draft.config.foldIcons = false;
        edit.baseline[L"plugins"][L"groups"].FlagTo(L"fold_original_icons", false);
    } else {
        filling    = true;
        edit.draft = session->rules;
        Config::Read(session->profilePath, edit.baseline);
        if (pages[CapturePage])
            edit.capture = edit.plugins.Capture()->preferences();
        SyncOptions(false);
    }
    if (pages[GroupsPage])
        Fill(session->ScanIcons(true));
    filling = false;
}
void SettingsWindow::Show(TraySession& tray, HWND owner, HICON icon, int page, const PluginSet& plugins) {
    edit.plugins = plugins;
    if (window)
        Select(page);
    else if (!Create(tray, owner, icon, page))
        return;
    ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
}
bool SettingsWindow::Create(TraySession& tray, HWND owner, HICON icon, int page) {
    filling                                 = true;
    session                                 = &tray;
    host                                    = owner;
    HINSTANCE      instance                 = GetModuleHandleW(nullptr);
    PROPSHEETPAGEW specs[SettingsPageCount] = {};
    // Page IDs remain stable when a disabled plugin removes earlier tabs.
    const bool groupsEnabled = edit.plugins.Has(PluginId::Groups);
    const bool visible[] = {groupsEnabled, groupsEnabled, edit.plugins.Has(PluginId::Capture), groupsEnabled, edit.plugins.Has(PluginId::Wallpaper),
                            true};
    static_assert(std::size(visible) == SettingsPageCount);
    int count = 0;
    for (int n = 0; n < SettingsPageCount; ++n) {
        if (!visible[n])
            continue;
        if (count == 0)
            firstPage = n;
        tabs[n]          = count;
        auto& spec       = specs[count++];
        spec             = {sizeof(spec), PSP_PREMATURE, instance};
        spec.pszTemplate = MAKEINTRESOURCEW(templates[n]);
        spec.pfnDlgProc  = PageProc;
        spec.lParam      = (LPARAM)this;
    }
    PROPSHEETHEADERW sheet{sizeof(sheet)};
    sheet.dwFlags    = PSH_MODELESS | PSH_PROPSHEETPAGE | PSH_USEHICON | PSH_NOCONTEXTHELP;
    sheet.hInstance  = instance;
    sheet.hIcon      = icon;
    sheet.pszCaption = L"TrayGroups 设置";
    sheet.nPages     = count;
    sheet.nStartPage = tabs[std::clamp(page, 0, SettingsPageCount - 1)];
    sheet.ppsp       = specs;
    window           = (HWND)PropertySheetW(&sheet);
    // 无模式属性页返回 HWND，不能按有符号整数的正负判断是否成功。
    if (!IsWindow(window)) {
        *this = {};
        tray.LogError(L"设置属性页创建失败");
        return false;
    }
    SetWindowSubclass(window, SheetProc, 1, (DWORD_PTR)this);
    auto groups = pages[GroupsPage], advanced = pages[AdvancedPage];
    if (groups) {
        list  = GetDlgItem(groups, IDC_ICON_LIST);
        group = GetDlgItem(groups, IDC_GROUP);
        scope = GetDlgItem(groups, IDC_SCOPE);
        match = GetDlgItem(advanced, IDC_MATCH);
        fold  = GetDlgItem(advanced, IDC_FOLD);
        UiStyle::InitColumns(list, {{L"图标", 58}, {L"分组", 22}, {L"状态", 20}});
        SendMessageW(group, CB_LIMITTEXT, 100, 0);
        SendMessageW(group, CB_SETCUEBANNER, 0, (LPARAM)L"选择或输入组名");
        for (auto text : {L"仅选中的图标", L"同一路径的所有图标", L"同一程序名的所有图标"})
            ComboBox_AddString(scope, text);
        ComboBox_SetCurSel(scope, 0);
        for (auto text : {L"路径 + 窗口类别 + 图标编号", L"路径 + 图标编号", L"路径 + 窗口类别 + 提示文字", L"自动 · 优先使用完整路径，冲突时细分"})
            ComboBox_AddString(match, text);
        if (!pages[CapturePage])
            ShowWindow(GetDlgItem(pages[AppearancePage], IDC_PANEL_CAPTURE), SW_HIDE);
        if (!edit.plugins.Has(PluginId::Resources))
            ShowWindow(GetDlgItem(advanced, IDC_RESOURCES), SW_HIDE);
    }
    if (!edit.plugins.Has(PluginId::Update))
        ShowWindow(GetDlgItem(pages[AboutPage], IDC_CHECK_UPDATE), SW_HIDE);
    for (int size : {ICON_BIG, ICON_SMALL})
        SendMessageW(window, WM_SETICON, size, (LPARAM)(HICON)icon);
    Reload();
    RECT placement = Placement();
    SetWindowPos(window, nullptr, placement.left, placement.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    if (auto capture = pages[CapturePage]) {
        SendDlgItemMessageW(capture, IDC_CAPTURE_DIRECTORY, EM_SETLIMITTEXT, 32767, 0);
        SendDlgItemMessageW(capture, IDC_CAPTURE_FORMAT, EM_SETLIMITTEXT, 255, 0);
        SendDlgItemMessageW(capture, IDC_CAPTURE_INTERVAL, EM_SETLIMITTEXT, 4, 0);
        SetDlgItemTextW(capture, IDC_CAPTURE_STATUS, edit.plugins.Capture()->status(false).c_str());
        SetTimer(window, 1, 1000, nullptr);
    }
    SetDlgItemTextW(pages[AboutPage], IDC_ABOUT_VERSION, L"TrayGroups " TRAYGROUPS_VERSION_W);
    return true;
}
