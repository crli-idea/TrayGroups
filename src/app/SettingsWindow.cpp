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
    if (!IsIconic(window) && GetWindowRect(window, &r) && !session->rules.config.SaveWindowPosition(session->ini, r.left, r.top))
        session->LogError(L"无法保存设置窗口位置");
}

static const wchar_t* SelectedMatchMode(HWND match) {
    auto index = ComboBox_GetCurSel(match);
    return MatchModes[(size_t)index < std::size(MatchModes) ? index : 0];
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
    auto summary = L"托盘图标 " + std::to_wstring(edit.rows.size()) + L"    T 面板 " + std::to_wstring(folded);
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
bool SettingsWindow::ApplyGroupEdit() {
    int  row                    = -1;
    auto name                   = Trim(WindowText(group));
    int  scopeIndex             = ComboBox_GetCurSel(scope);
    edit.draft.config.iconMatch = SelectedMatchMode(match);
    std::vector<int> selected;
    while ((row = ListView_GetNextItem(list, row, LVNI_SELECTED)) != -1)
        selected.push_back(row);
    auto kind   = scopeIndex == 1 ? Scope::Path : scopeIndex == 2 ? Scope::Program : Scope::Icon;
    auto result = edit.Assign(*session, kind, name, selected);
    if (result != EditResult::Applied) {
        const wchar_t* message = result == EditResult::MissingPath ? L"无法读取该图标的程序路径。"
                                 : result == EditResult::Changed   ? L"图标已变化，请重新打开设置后再选择。"
                                                                   : L"无法唯一区分图标，请更换识别方式或选择其他作用范围。";
        MessageBoxW(window, message, L"请重新选择", MB_ICONWARNING);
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
    auto check = [&](int id, bool& field) {
        if (reading)
            field = IsDlgButtonChecked(pages[AppearancePage], id) == BST_CHECKED;
        else
            CheckDlgButton(pages[AppearancePage], id, field ? BST_CHECKED : BST_UNCHECKED);
    };
    auto text = [&](int id, std::wstring& field) {
        if (reading)
            field = Trim(WindowText(GetDlgItem(pages[CapturePage], id)));
        else
            SetDlgItemTextW(pages[CapturePage], id, field.c_str());
    };
    check(IDC_PANEL_NAMES, panel.showNames);
    check(IDC_PANEL_CAPTURE, panel.showCapture);
    text(IDC_CAPTURE_DIRECTORY, capture.directory);
    text(IDC_CAPTURE_FORMAT, capture.format);
    using TrayConfig::Panel;
    return number(AppearancePage, IDC_PANEL_WIDTH, panel.width, Panel::Width) &&
           number(AppearancePage, IDC_PANEL_ICON_SIZE, panel.iconSize, Panel::IconSize) &&
           number(AppearancePage, IDC_PANEL_COLUMNS, panel.columns, Panel::Columns) &&
           number(CapturePage, IDC_CAPTURE_INTERVAL, capture.intervalMinutes, {1, 1440});
}
bool SettingsWindow::Apply(bool closing) {
    if (editing && !ApplyGroupEdit())
        return false;
    edit.draft.config.iconMatch = SelectedMatchMode(match);
    edit.draft.config.foldIcons = Button_GetCheck(fold) == BST_CHECKED;
    if (!SyncOptions(true))
        return false;
    std::wstring error;
    using Result = SettingsDraft::Result;
    auto result  = edit.Apply(session->rules, DebugLog::enabled.load(), session->ini, session->root, error);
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
    for (HWND page : pages)
        PropSheet_UnChanged(window, page);
    return true;
}
void SettingsWindow::ShowSelectedIcon() {
    int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if ((size_t)row >= edit.icons.size()) {
        MessageBoxW(window, L"请先选择一个图标。", L"图标详情", MB_ICONINFORMATION);
        return;
    }
    if (auto icon = edit.Inspect(*session, row)) {
        const auto& config = edit.draft.config;
        TrayInspector::ShowIcon(window, *icon, config.iconMatch, config.foldIcons);
        return;
    }
    MessageBoxW(window, L"图标已退出或重建，请重新打开设置刷新列表。", L"图标详情", MB_ICONINFORMATION);
}
// 控件只通知所属属性页。外层窗口只处理关闭、位置及状态刷新。
INT_PTR CALLBACK SettingsWindow::PageProc(HWND page, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        auto& spec  = *(PROPSHEETPAGEW*)l;
        auto& sheet = *(SettingsWindow*)spec.lParam;
        SetWindowLongPtrW(page, GWLP_USERDATA, spec.lParam);
        auto tab = std::ranges::find(templates, LOWORD(spec.pszTemplate));
        if (tab == std::end(templates))
            return FALSE;
        sheet.pages[tab - templates] = page;
        EnableThemeDialogTexture(page, ETDT_ENABLETAB);
        return TRUE;
    }
    auto* state = (SettingsWindow*)GetWindowLongPtrW(page, GWLP_USERDATA);
    if (!state)
        return FALSE;
    auto& sheet     = *state;
    bool  wallpaper = page == sheet.pages[MonitorsPage];
    if (message == WM_DESTROY && wallpaper)
        WallpaperPage::Destroy(page);
    if (message == WM_NOTIFY) {
        const auto& header = *(NMHDR*)l;
        if (header.code == PSN_SETACTIVE && wallpaper)
            WallpaperPage::Initialize(page, sheet.session->root, sheet.edit.wallpaper);
        if (header.code == PSN_APPLY) {
            // 所有页面共用一次提交，其他页只确认通知。
            bool ok = page != sheet.pages[GroupsPage] || sheet.Apply(((PSHNOTIFY*)l)->lParam != 0);
            SetWindowLongPtrW(page, DWLP_MSGRESULT, ok ? PSNRET_NOERROR : PSNRET_INVALID_NOCHANGEPAGE);
            return TRUE;
        }
        if (header.hwndFrom != sheet.list)
            return FALSE;
        if (header.code == LVN_GETINFOTIPW) {
            UiStyle::SetIconTip(l, sheet.edit.icons, true);
            return TRUE;
        }
        if (header.code == LVN_ITEMCHANGED) {
            auto& change = *(NMLISTVIEW*)l;
            if (!sheet.filling && !sheet.editing && (change.uChanged & LVIF_STATE) && !(change.uOldState & LVIS_SELECTED) &&
                (change.uNewState & LVIS_SELECTED) && (size_t)change.iItem < sheet.edit.icons.size())
                SetWindowTextW(sheet.group, sheet.edit.rows[change.iItem].group.c_str());
            return TRUE;
        }
        return FALSE;
    }
    if (message != WM_COMMAND)
        return FALSE;
    if (wallpaper)
        return WallpaperPage::Command(page, w);
    if (sheet.filling)
        return FALSE;
    // 按控件和通知组合分派，焦点改变不会标记为编辑。
    switch (w) {
    case IDC_ICON_DETAILS:
        sheet.ShowSelectedIcon();
        return TRUE;
    case IDC_CHECK_UPDATE:
    case IDC_RESOURCES:
    case IDC_RESTORE_ALL:
    case IDC_CAPTURE_NOW:
    case IDC_CAPTURE_FOLDER:
        SendMessageW(sheet.host, WM_COMMAND, w, 0);
        return TRUE;
    case IDC_MANAGE_RULES:
        if ((sheet.editing && !sheet.ApplyGroupEdit()) ||
            !TrayInspector::ManageRules(sheet.window, sheet.edit.draft, [&sheet] { return sheet.session->ScanIcons(false); }))
            return TRUE;
        sheet.Fill(sheet.session->ScanIcons(true));
        break;
    case MAKEWPARAM(IDC_GROUP, CBN_SELCHANGE):
        // CBN_SELCHANGE 在编辑框文字更新前到达，让系统同步当前选中项。
        ComboBox_SetCurSel(sheet.group, ComboBox_GetCurSel(sheet.group));
        [[fallthrough]];
    case MAKEWPARAM(IDC_GROUP, CBN_EDITCHANGE):
        sheet.editing = true;
        break;
    case IDC_UNGROUP:
        SetWindowTextW(sheet.group, L"");
        if (!sheet.ApplyGroupEdit())
            return TRUE;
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
    PropSheet_Changed(sheet.window, page);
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
        SetDlgItemTextW(sheet.pages[CapturePage], IDC_CAPTURE_STATUS, CaptureTimer::StatusText().c_str());
        return 0;
    }
    if (message == WM_EXITSIZEMOVE)
        sheet.RememberPosition();
    if (message == WM_DISPLAYCHANGE)
        WallpaperPage::Refresh(sheet.pages[MonitorsPage]);
    if (message == WM_NCDESTROY) {
        KillTimer(window, 1);
        sheet.RememberPosition();
        RemoveWindowSubclass(window, SheetProc, id);
        auto result = DefSubclassProc(window, message, w, l);
        sheet       = {};
        return result;
    }
    auto result = DefSubclassProc(window, message, w, l);
    // 无模式 PropertySheet 在确定/取消后需要宿主销毁，不遗留空白窗口。
    if (message == WM_COMMAND && LOWORD(w) == IDOK && !sheet.filling && IsWindow(window) && !PropSheet_GetCurrentPageHwnd(window))
        DestroyWindow(window);
    return result;
}
// 无模式属性页也可能在预处理键盘/系统消息时结束；所有消息入口共用销毁检查。
bool SettingsWindow::Process(MSG& message) {
    if (!window)
        return false;
    bool handled = PropSheet_IsDialogMessage(window, &message) != FALSE;
    if (IsWindow(window) && !PropSheet_GetCurrentPageHwnd(window))
        DestroyWindow(window);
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
    if (!position) {
        x = work.left + 40;
        y = work.top + 40;
    }
    return UiStyle::FitToWorkArea(work, x, y, width, height);
}
void SettingsWindow::Reload() {
    if (!window)
        return;
    edit.draft = session->rules;
    Fill(session->ScanIcons(true));
    filling      = true;
    edit.capture = CaptureTimer::GetPreferences();
    SyncOptions(false);
    filling = false;
}

void SettingsWindow::Show(TraySession& tray, HWND owner, HICON icon, int page) {
    if (window) {
        ShowWindow(window, SW_RESTORE);
        Select(page);
        SetForegroundWindow(window);
        return;
    }
    filling                                 = true;
    session                                 = &tray;
    host                                    = owner;
    HINSTANCE      instance                 = GetModuleHandleW(nullptr);
    PROPSHEETPAGEW specs[SettingsPageCount] = {};
    for (int n = 0; n < SettingsPageCount; ++n) {
        specs[n]             = {sizeof(specs[n]), PSP_PREMATURE, instance};
        specs[n].pszTemplate = MAKEINTRESOURCEW(templates[n]);
        specs[n].pfnDlgProc  = PageProc;
        specs[n].lParam      = (LPARAM)this;
    }
    PROPSHEETHEADERW sheet{sizeof(sheet)};
    sheet.dwFlags    = PSH_MODELESS | PSH_PROPSHEETPAGE | PSH_USEHICON | PSH_NOCONTEXTHELP;
    sheet.hInstance  = instance;
    sheet.hIcon      = icon;
    sheet.pszCaption = L"TrayGroups 设置";
    sheet.nPages     = SettingsPageCount;
    sheet.nStartPage = std::clamp(page, 0, SettingsPageCount - 1);
    sheet.ppsp       = specs;
    window           = (HWND)PropertySheetW(&sheet);
    // 无模式属性页返回 HWND，不能按有符号整数的正负判断是否成功。
    if (!IsWindow(window)) {
        *this = {};
        tray.LogError(L"设置属性页创建失败");
        return;
    }
    SetWindowSubclass(window, SheetProc, 1, (DWORD_PTR)this);
    auto groups = pages[GroupsPage], advanced = pages[AdvancedPage];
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
    for (int size : {ICON_BIG, ICON_SMALL})
        SendMessageW(window, WM_SETICON, size, (LPARAM)(HICON)icon);
    Reload();
    RECT placement = Placement();
    SetWindowPos(window, nullptr, placement.left, placement.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SendDlgItemMessageW(pages[CapturePage], IDC_CAPTURE_DIRECTORY, EM_SETLIMITTEXT, 32767, 0);
    SendDlgItemMessageW(pages[CapturePage], IDC_CAPTURE_FORMAT, EM_SETLIMITTEXT, 255, 0);
    SendDlgItemMessageW(pages[CapturePage], IDC_CAPTURE_INTERVAL, EM_SETLIMITTEXT, 4, 0);
    SetDlgItemTextW(pages[CapturePage], IDC_CAPTURE_STATUS, CaptureTimer::StatusText().c_str());
    SetDlgItemTextW(pages[AboutPage], IDC_ABOUT_VERSION, L"TrayGroups " TRAYGROUPS_VERSION_W);
    for (HWND current : pages)
        PropSheet_UnChanged(window, current);
    SetTimer(window, 1, 1000, nullptr);
    ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
}
