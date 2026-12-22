// 主窗口私有设置页实现；布局定义在 resources/TrayGroups.rc。
// PropertySheet 管理分页和标准按钮；编辑副本只在应用时保存。
#pragma once
#include "TrayInspector.h"
#include "TraySettingsIds.h"
#include "UiStyle.h"
#include "WallpaperPage.h"
#include <uxtheme.h>
static std::wstring ControlText(HWND control) {
    return Trim(WindowText(control));
}
using TrayConfig::MatchModes;
static const wchar_t* SelectedMatchMode() {
    auto index = SendMessageW(app.sheet.match, CB_GETCURSEL, 0, 0);
    return MatchModes[index >= 0 && (size_t)index < std::size(MatchModes) ? index : 0];
}
static void SelectComboText(HWND combo) {
    int  row    = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
    auto length = SendMessageW(combo, CB_GETLBTEXTLEN, row, 0);
    if (length == CB_ERR)
        return;
    std::wstring text(length + 1, 0);
    if (SendMessageW(combo, CB_GETLBTEXT, row, (LPARAM)text.data()) != CB_ERR)
        SetWindowTextW(combo, text.c_str());
}
static const wchar_t* VisibilityLabel(const TrayItem& item, TrayPanel::Status status) {
    using TrayPanel::Status;
    switch (status) {
    case Status::Registered:
        return L"已折叠";
    case Status::Callback:
        return L"仅在面板";
    case Status::Candidate:
        return L"推测匹配";
    case Status::Pending:
        return L"待确认";
    case Status::NoCallback:
        return L"无可用回调";
    case Status::NoRule:
        return item.state & TBSTATE_HIDDEN ? L"系统已隐藏" : L"未分组";
    case Status::Visible:
        if (!app.sheet.draft.config.foldIcons)
            return L"已暂停";
        return item.addressKnown ? L"仍在托盘" : L"待核验";
    }
    return L"";
}
static void ShowAssignments() {
    size_t folded = 0, pending = 0;
    for (size_t n = 0; n < app.sheet.icons.size(); ++n) {
        const auto& icon = app.sheet.icons[n];
        auto        row  = TrayPanel::Decide(icon, app.sheet.draft.config);
        folded += row.Shown();
        pending += icon.pending;
        ListView_SetItemText(app.sheet.list, n, 1, (LPWSTR)(row.group.empty() ? L"—" : row.group.c_str()));
        ListView_SetItemText(app.sheet.list, n, 2, (LPWSTR)VisibilityLabel(icon, row.status));
    }
    auto summary = L"托盘图标 " + Number(app.sheet.icons.size()) + L"    T 面板 " + Number(folded);
    if (pending)
        summary += L"    待确认 " + Number(pending);
    SetDlgItemTextW(app.sheet.pages[0], IDC_UI_SUBTITLE, summary.c_str());
}
// 设置列表只更新当前草稿。详情与规则对话框自行预览，取消后不影响上层。
static void FillSettings(std::vector<TrayItem> scan = ScanIcons(true)) {
    app.sheet.filling = true;
    SendMessageW(app.sheet.list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(app.sheet.list);
    FreeItems(app.sheet.icons);
    app.sheet.draft.ResolveGroups(scan);
    TrayPanel::ResolveHints(scan, app.sheet.draft.config, app.icons, ExplorerProbe());
    for (size_t index : TrayPanel::DisplayOrder(TrayPanel::Build(scan, app.sheet.draft.config)))
        app.sheet.icons.push_back(std::move(scan[index]));
    if (app.sheet.images)
        ListView_SetImageList(app.sheet.list, nullptr, LVSIL_SMALL);
    // 系统列表按图像高度排版。将图标居中画入带留白的行，避免相邻图标贴在一起。
    int                  cell = UiStyle::Scale(app.sheet.list, 20), size = UiStyle::Scale(app.sheet.list, 16);
    UiStyle::IconPainter painter(cell, size);
    app.sheet.images = ImageList_Create(cell, cell, ILC_COLOR24, (int)app.sheet.icons.size() + 1, 4);
    ListView_SetImageList(app.sheet.list, app.sheet.images, LVSIL_SMALL);
    for (size_t n = 0; n < app.sheet.icons.size(); n++) {
        auto& icon = app.sheet.icons[n];
        UiStyle::Insert(app.sheet.list, (int)n, FriendlyIconName(icon), AddDisplayIcon(painter, app.sheet.images, icon));
    }
    ShowAssignments();
    SendMessageW(app.sheet.list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(app.sheet.list, nullptr, TRUE);
    SendMessageW(app.sheet.group, CB_RESETCONTENT, 0, 0);
    for (const auto& name : app.sheet.draft.config.GroupNames())
        SendMessageW(app.sheet.group, CB_ADDSTRING, 0, (LPARAM)name.c_str());
    for (size_t i = 0; i < std::size(MatchModes); ++i)
        if (app.sheet.draft.config.iconMatch == MatchModes[i])
            SendMessageW(app.sheet.match, CB_SETCURSEL, i, 0);
    SendMessageW(app.sheet.fold, BM_SETCHECK, app.sheet.draft.config.foldIcons ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(app.sheet.group, L"");
    app.sheet.editing = false;
    app.sheet.filling = false;
}
static bool ApplyGroupEdit() {
    int  row                         = -1;
    auto group                       = ControlText(app.sheet.group);
    int  scope                       = (int)SendMessageW(app.sheet.scope, CB_GETCURSEL, 0, 0);
    app.sheet.draft.config.iconMatch = SelectedMatchMode();
    std::vector<int> selected;
    while ((row = ListView_GetNextItem(app.sheet.list, row, LVNI_SELECTED)) != -1)
        selected.push_back(row);
    auto       kind   = scope == 1 ? Scope::Path : scope == 2 ? Scope::Program : Scope::Icon;
    auto       live   = kind == Scope::Icon && !selected.empty() ? ScanIcons(false) : std::vector<TrayItem>{};
    const auto result = app.sheet.draft.Assign(kind, group, selected, app.sheet.icons, live);
    if (result != EditResult::Applied) {
        const wchar_t* message = result == EditResult::MissingPath ? L"无法读取该图标的程序路径。"
                                 : result == EditResult::Changed   ? L"图标已变化，请重新打开设置后再选择。"
                                                                   : L"无法唯一区分图标，请更换识别方式或选择其他作用范围。";
        MessageBoxW(app.sheet.window, message, L"请重新选择", MB_ICONWARNING);
        return false;
    }
    app.sheet.draft.ResolveGroups(app.sheet.icons);
    TrayPanel::ResolveHints(app.sheet.icons, app.sheet.draft.config, app.icons, ExplorerProbe());
    ShowAssignments();
    app.sheet.editing = false;
    return true;
}
static void SelectSettingsPage(int page) {
    if (app.sheet.window && page >= 0 && page < SettingsPageCount)
        PropSheet_SetCurSel(app.sheet.window, nullptr, page);
}
static void SettingsChanged() {
    if (!app.sheet.filling && app.sheet.window && app.sheet.pages[0])
        PropSheet_Changed(app.sheet.window, app.sheet.pages[0]);
}
// 双向绑定非分组字段。打开、重载和应用只维护一份控件、范围与配置字段的映射。
static bool SyncOptions(CaptureTimer::Preferences& capture, bool reading) {
    auto& sheet  = app.sheet;
    auto& panel  = sheet.draft.config.panel;
    auto  number = [&](int page, int id, auto& field, TrayConfig::Range range) {
        HWND parent = sheet.pages[page];
        if (!reading)
            return SetDlgItemInt(parent, id, field, FALSE) != FALSE;
        BOOL valid = FALSE;
        UINT n     = GetDlgItemInt(parent, id, &valid, FALSE);
        if (valid && n >= (UINT)range.min && n <= (UINT)range.max) {
            field = n;
            return true;
        }
        SelectSettingsPage(page);
        SetFocus(GetDlgItem(parent, id));
        MessageBoxW(sheet.window, L"请输入说明范围内的整数。", L"数值无效", MB_ICONWARNING);
        return false;
    };
    auto check = [&](int id, bool& field) {
        if (reading)
            field = IsDlgButtonChecked(sheet.pages[1], id) == BST_CHECKED;
        else
            CheckDlgButton(sheet.pages[1], id, field ? BST_CHECKED : BST_UNCHECKED);
    };
    auto text = [&](int id, std::wstring& field) {
        if (reading)
            field = ControlText(GetDlgItem(sheet.pages[2], id));
        else
            SetDlgItemTextW(sheet.pages[2], id, field.c_str());
    };
    check(IDC_PANEL_NAMES, panel.showNames);
    check(IDC_PANEL_CAPTURE, panel.showCapture);
    text(IDC_CAPTURE_DIRECTORY, capture.directory);
    text(IDC_CAPTURE_FORMAT, capture.format);
    using TrayConfig::Panel;
    return number(1, IDC_PANEL_WIDTH, panel.width, Panel::Width) && number(1, IDC_PANEL_ICON_SIZE, panel.iconSize, Panel::IconSize) &&
           number(1, IDC_PANEL_COLUMNS, panel.columns, Panel::Columns) && number(2, IDC_CAPTURE_INTERVAL, capture.intervalMinutes, {1, 1440});
}
static bool ApplySettings(HWND h, bool closing) {
    if (app.sheet.editing && !ApplyGroupEdit())
        return false;
    auto& draft            = app.sheet.draft;
    draft.config.iconMatch = SelectedMatchMode();
    draft.config.foldIcons = SendMessageW(app.sheet.fold, BM_GETCHECK, 0, 0) == BST_CHECKED;
    CaptureTimer::Preferences capture;
    if (!SyncOptions(capture, true))
        return false;
    bool                     captureChanged = app.sheet.CaptureChanged(capture);
    std::wstring             error;
    PortableIni::Transaction update(app.ini);
    if (captureChanged && !CaptureTimer::StagePreferences(capture, update.text, error)) {
        SelectSettingsPage(2);
        MessageBoxW(h, error.c_str(), L"截图设置无效", MB_ICONWARNING);
        return false;
    }
    auto changes = app.sheet.Prepare(app.rules, DebugLog::enabled.load());
    // 所有页面共用一份草稿。系统壁纸和文件提交都成功后，才更新内存和计时器。
    if (changes.saveConfig)
        update.text = draft.config.Merge(update.text);
    if (!WallpaperPage::Apply(app.sheet.pages[4], error, &update)) {
        MessageBoxW(h, error.c_str(), L"未能应用设置", MB_ICONERROR);
        return false;
    }
    if (captureChanged)
        CaptureTimer::ApplyPreferences(capture);
    app.sheet.capture = capture;
    if (changes.saveConfig)
        app.rules.config = draft.config;
    if (changes.refreshTray) {
        app.rules.bindings = draft.bindings;
        // 关闭折叠时才全部恢复。普通分组变更只处理新增和取消的图标。
        Refresh(!app.rules.config.foldIcons);
        draft = app.rules;
        if (!closing)
            FillSettings();
    }
    for (HWND page : app.sheet.pages)
        PropSheet_UnChanged(h, page);
    return true;
}
static INT_PTR SettingsCommands(HWND h, UINT msg, WPARAM w, LPARAM l) {
    auto& sheet = app.sheet;
    auto& rules = sheet.draft;
    if (msg == WM_COMMAND) {
        switch (LOWORD(w)) {
        case IDC_ICON_DETAILS: {
            int row = ListView_GetNextItem(sheet.list, -1, LVNI_SELECTED);
            if (row < 0 || row >= (int)sheet.icons.size()) {
                MessageBoxW(h, L"请先选择一个图标。", L"图标详情", MB_ICONINFORMATION);
                break;
            }
            auto live = ScanIcons(false);
            rules.Preview(live);
            TrayPanel::ResolveHints(live, rules.config, app.icons, ExplorerProbe());
            for (auto& icon : live)
                if (SameRuntime(icon, sheet.icons[row])) {
                    TrayPanel::ApplyHint(icon, rules.config);
                    TrayInspector::ShowIcon(h, icon, rules.config.iconMatch, rules.config.foldIcons);
                    return TRUE;
                }
            MessageBoxW(h, L"图标已退出或重建，请重新打开设置刷新列表。", L"图标详情", MB_ICONINFORMATION);
            break;
        }
        case IDC_MANAGE_RULES:
            if (sheet.editing && !ApplyGroupEdit())
                break;
            if (TrayInspector::ManageRules(h, rules, [] { return ScanIcons(false); })) {
                FillSettings();
                SettingsChanged();
            }
            break;
        case IDC_GROUP:
            if (sheet.filling || (HIWORD(w) != CBN_EDITCHANGE && HIWORD(w) != CBN_SELCHANGE))
                return FALSE;
            if (HIWORD(w) == CBN_SELCHANGE)
                SelectComboText(sheet.group);
            sheet.editing = true;
            break;
        case IDC_UNGROUP:
            SetWindowTextW(sheet.group, L"");
            ApplyGroupEdit();
            break;
        case IDC_CHECK_UPDATE:
            CheckForUpdates();
            break;
        case IDC_RESOURCES:
            ShowResources();
            break;
        case IDC_RESTORE_ALL:
            PostMessageW(app.window, RestoreAllApp, 0, 0);
            break;
        case IDC_CAPTURE_NOW:
            CaptureTimer::HandleMenu(CaptureTimer::CaptureNowCommand);
            break;
        case IDC_CAPTURE_FOLDER:
            CaptureTimer::HandleMenu(CaptureTimer::FolderCommand);
            break;
        default:
            return FALSE;
        }
        return TRUE;
    }
    if (msg != WM_NOTIFY || ((NMHDR*)l)->hwndFrom != sheet.list)
        return FALSE;
    if (((NMHDR*)l)->code == LVN_GETINFOTIPW)
        SetIconTip(l, sheet.icons, true);
    if (((NMHDR*)l)->code == LVN_ITEMCHANGED && !sheet.filling && !sheet.editing) {
        auto& change = *(NMLISTVIEW*)l;
        if ((change.uChanged & LVIF_STATE) && !(change.uOldState & LVIS_SELECTED) && (change.uNewState & LVIS_SELECTED) &&
            (size_t)change.iItem < sheet.icons.size())
            SetWindowTextW(sheet.group, TrayPanel::Decide(sheet.icons[change.iItem], rules.config).group.c_str());
    }
    return TRUE;
}
// 系统属性页先创建全部页面，以便应用时集中验证并提交编辑副本。
static INT_PTR CALLBACK SettingsPageProc(HWND page, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        auto* descriptor                    = (PROPSHEETPAGEW*)l;
        app.sheet.pages[descriptor->lParam] = page;
        EnableThemeDialogTexture(page, ETDT_ENABLETAB);
        return TRUE;
    }
    // 壁纸页自行区分用户编辑与内部刷新，不能把刷新文本误记为全局草稿修改。
    if (page == app.sheet.pages[4] && (message == WM_COMMAND || message == WM_DESTROY))
        return WallpaperPage::Handle(page, message, w, l);
    if (message == WM_NOTIFY) {
        auto* header = (NMHDR*)l;
        if (page == app.sheet.pages[4] && header->code == PSN_SETACTIVE)
            WallpaperPage::Initialize(page, app.root);
        if (header->code == PSN_APPLY) {
            auto* notification = reinterpret_cast<const PSHNOTIFY*>(l);
            bool  success      = page != app.sheet.pages[0] || ApplySettings(app.sheet.window, notification->lParam != 0);
            SetWindowLongPtrW(page, DWLP_MSGRESULT, success ? PSNRET_NOERROR : PSNRET_INVALID_NOCHANGEPAGE);
            return TRUE;
        }
        if (header->code == PSN_KILLACTIVE) {
            SetWindowLongPtrW(page, DWLP_MSGRESULT, FALSE);
            return TRUE;
        }
    }
    if (message == WM_COMMAND) {
        int event = HIWORD(w), id = LOWORD(w);
        if (event == EN_CHANGE || event == CBN_EDITCHANGE || event == CBN_SELCHANGE ||
            (event == BN_CLICKED && (id == IDC_FOLD || id == IDC_PANEL_NAMES || id == IDC_PANEL_CAPTURE || id == IDC_UNGROUP)))
            SettingsChanged();
    }
    if (message == WM_COMMAND || message == WM_NOTIFY)
        return SettingsCommands(app.sheet.window, message, w, l);
    return FALSE;
}
static LRESULT CALLBACK SettingsSheetProc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    // 这些页面没有取消确认；关闭与取消均丢弃草稿并立即释放无模式窗口。
    if (message == WM_CLOSE || (message == WM_SYSCOMMAND && (w & 0xfff0) == SC_CLOSE) || (message == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        DestroyWindow(window);
        return 0;
    }
    if (message == WM_TIMER && w == 1 && IsWindowVisible(app.sheet.pages[2])) {
        SetDlgItemTextW(app.sheet.pages[2], IDC_CAPTURE_STATUS, CaptureTimer::StatusText().c_str());
        return 0;
    }
    if (message == WM_EXITSIZEMOVE)
        RememberSettingsPosition(window);
    if (message == WM_DISPLAYCHANGE) {
        WallpaperPage::Refresh(app.sheet.pages[4]);
    }
    if (message == WM_NCDESTROY) {
        KillTimer(window, 1);
        RememberSettingsPosition(window);
        RemoveWindowSubclass(window, SettingsSheetProc, id);
        auto result = DefSubclassProc(window, message, w, l);
        app.sheet   = {};
        return result;
    }
    if ((message == WM_COMMAND && LOWORD(w) != IDC_APPLY && LOWORD(w) != IDOK && LOWORD(w) != IDCANCEL) ||
        (message == WM_NOTIFY && ((NMHDR*)l)->hwndFrom == app.sheet.list)) {
        if (SettingsCommands(window, message, w, l))
            return TRUE;
    }
    auto result = DefSubclassProc(window, message, w, l);
    // 无模式 PropertySheet 在确定/取消后需要宿主销毁，不遗留空白窗口。
    if (!app.sheet.filling && (message == WM_COMMAND || message == WM_CLOSE) && IsWindow(window) && !PropSheet_GetCurrentPageHwnd(window))
        DestroyWindow(window);
    return result;
}
// 无模式属性页也可能在预处理键盘/系统消息时结束；所有消息入口共用销毁检查。
static bool ProcessSettingsMessage(MSG& message) {
    HWND window = app.sheet.window;
    if (!window)
        return false;
    bool handled = PropSheet_IsDialogMessage(window, &message) != FALSE;
    if (IsWindow(window) && !PropSheet_GetCurrentPageHwnd(window))
        DestroyWindow(window);
    return handled;
}
static int CALLBACK SettingsSheetCallback(HWND window, UINT message, LPARAM) {
    if (message == PSCB_INITIALIZED) {
        app.sheet.window = window;
        SetWindowSubclass(window, SettingsSheetProc, 1, 0);
    }
    return 0;
}
static RECT SettingsRect() {
    RECT bounds{};
    GetWindowRect(app.sheet.window, &bounds);
    int         width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    int         x = app.sheet.draft.config.settingsX, y = app.sheet.draft.config.settingsY;
    RECT        desired{x, y, x + width, y + height};
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&desired, MONITOR_DEFAULTTONEAREST), &monitor);
    auto work = monitor.rcWork;
    if (!app.sheet.draft.config.haveSettingsPosition) {
        x = work.left + 40;
        y = work.top + 40;
    }
    x = std::max((int)work.left, std::min(x, (int)work.right - width));
    y = std::max((int)work.top, std::min(y, (int)work.bottom - height));
    return {x, y, x + width, y + height};
}
static void ReloadSettingsPage() {
    if (!app.sheet.window)
        return;
    app.sheet.draft = app.rules;
    FillSettings();
    app.sheet.filling = true;
    app.sheet.capture = CaptureTimer::GetPreferences();
    SyncOptions(app.sheet.capture, false);
    app.sheet.filling = false;
}

static void ShowSettings(int page) {
    ClosePopup();
    if (app.sheet.window && IsWindow(app.sheet.window)) {
        ShowWindow(app.sheet.window, SW_RESTORE);
        SelectSettingsPage(page);
        SetForegroundWindow(app.sheet.window);
        return;
    }
    app.sheet.filling                       = true;
    HINSTANCE      instance                 = GetModuleHandleW(nullptr);
    const int      templates[]              = {IDD_GROUPS, IDD_APPEARANCE, IDD_CAPTURE, IDD_ADVANCED, IDD_WALLPAPER, IDD_ABOUT};
    PROPSHEETPAGEW pages[SettingsPageCount] = {};
    for (int n = 0; n < SettingsPageCount; ++n) {
        pages[n]             = {sizeof(pages[n]), PSP_PREMATURE, instance};
        pages[n].pszTemplate = MAKEINTRESOURCEW(templates[n]);
        pages[n].pfnDlgProc  = SettingsPageProc;
        pages[n].lParam      = n;
    }
    if (!app.icon)
        app.icon = MakeAppIcon();
    PROPSHEETHEADERW sheet{sizeof(sheet)};
    sheet.dwFlags     = PSH_MODELESS | PSH_PROPSHEETPAGE | PSH_USECALLBACK | PSH_USEHICON | PSH_NOCONTEXTHELP;
    sheet.hInstance   = instance;
    sheet.hIcon       = app.icon;
    sheet.pszCaption  = L"TrayGroups 设置";
    sheet.nPages      = SettingsPageCount;
    sheet.nStartPage  = std::clamp(page, 0, SettingsPageCount - 1);
    sheet.ppsp        = pages;
    sheet.pfnCallback = SettingsSheetCallback;
    auto created      = PropertySheetW(&sheet);
    // 无模式属性页返回 HWND，不能按有符号整数的正负判断是否成功。
    if (!IsWindow((HWND)created)) {
        app.sheet = {};
        LogError(L"设置属性页创建失败");
        return;
    }
    app.sheet.window = (HWND)created;
    app.sheet.tabs   = PropSheet_GetTabControl(app.sheet.window);
    auto group = app.sheet.pages[0], advanced = app.sheet.pages[3];
    app.sheet.list  = GetDlgItem(group, IDC_ICON_LIST);
    app.sheet.group = GetDlgItem(group, IDC_GROUP);
    app.sheet.scope = GetDlgItem(group, IDC_SCOPE);
    app.sheet.match = GetDlgItem(advanced, IDC_MATCH);
    app.sheet.fold  = GetDlgItem(advanced, IDC_FOLD);
    UiStyle::InitColumns(app.sheet.list, {{L"图标", 58}, {L"分组", 22}, {L"状态", 20}});
    SendMessageW(app.sheet.group, CB_LIMITTEXT, 100, 0);
    SendMessageW(app.sheet.group, CB_SETCUEBANNER, 0, (LPARAM)L"选择或输入组名");
    for (auto text : {L"仅选中的图标", L"同一路径的所有图标", L"同一程序名的所有图标"})
        SendMessageW(app.sheet.scope, CB_ADDSTRING, 0, (LPARAM)text);
    SendMessageW(app.sheet.scope, CB_SETCURSEL, 0, 0);
    for (auto text : {L"路径 + 窗口类别 + 图标编号", L"路径 + 图标编号", L"路径 + 窗口类别 + 提示文字", L"自动 · 优先使用完整路径，冲突时细分"})
        SendMessageW(app.sheet.match, CB_ADDSTRING, 0, (LPARAM)text);
    for (int size : {ICON_BIG, ICON_SMALL})
        SendMessageW(app.sheet.window, WM_SETICON, size, (LPARAM)(HICON)app.icon);
    ReloadSettingsPage();
    RECT placement = SettingsRect();
    SetWindowPos(app.sheet.window, nullptr, placement.left, placement.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SendDlgItemMessageW(app.sheet.pages[2], IDC_CAPTURE_DIRECTORY, EM_SETLIMITTEXT, 32767, 0);
    SendDlgItemMessageW(app.sheet.pages[2], IDC_CAPTURE_FORMAT, EM_SETLIMITTEXT, 255, 0);
    SendDlgItemMessageW(app.sheet.pages[2], IDC_CAPTURE_INTERVAL, EM_SETLIMITTEXT, 4, 0);
    SetDlgItemTextW(app.sheet.pages[2], IDC_CAPTURE_STATUS, CaptureTimer::StatusText().c_str());
    SetDlgItemTextW(app.sheet.pages[5], IDC_ABOUT_VERSION, L"TrayGroups " TRAYGROUPS_WIDEN(TRAYGROUPS_VERSION_TEXT));
    app.sheet.filling = false;
    for (HWND current : app.sheet.pages)
        PropSheet_UnChanged(app.sheet.window, current);
    SetTimer(app.sheet.window, 1, 1000, nullptr);
    SelectSettingsPage(page);
    ShowWindow(app.sheet.window, SW_RESTORE);
    SetForegroundWindow(app.sheet.window);
}
