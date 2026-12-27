#include "../common/Win32.h"

#include "../capture/Format.h"
#include "../common/AppVersion.h"
#include "../common/DebugLog.h"
#include "../common/tg/win32/Controls.h"
#include "../common/tg/win32/Form.h"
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
void SettingsWindow::Fill(std::optional<std::vector<TrayItem>> scan) {
    filling = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    images = edit.plugins.Groups()->populate(edit.Editor(*session), list, scan ? &*scan : nullptr);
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
    auto result     = edit.plugins.Groups()->assign(edit.Editor(*session), kind, ungroup ? L"" : Trim(WindowText(group)), selected);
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
namespace {
constexpr tg::win32::Form panelForm{TrayConfig::PanelFields,
                                    {IDC_PANEL_WIDTH, IDC_PANEL_ICON_SIZE, IDC_PANEL_COLUMNS, IDC_PANEL_NAMES, IDC_PANEL_CAPTURE},
                                    {IDC_WIDTH_SLIDER, IDC_SIZE_SLIDER}};
void                      PreviewName(HWND page, const std::wstring& format) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    auto name = format.empty() ? std::wstring{} : CaptureTimer::FormatName(format, now);
    auto text = name.empty() ? L"文件名格式无效，请使用 HH-mm 等格式。"
                             : L"合成截图示例：" + CaptureTimer::FormatName(L"yyyy-MM-dd", now) + L"\\" + name + L".png";
    SetDlgItemTextW(page, IDC_FORM_NOTE, text.c_str());
}
constexpr tg::win32::Form captureForm{CaptureTimer::Fields,
                                      {IDC_CAPTURE_INTERVAL, IDC_CAPTURE_DIRECTORY, IDC_CAPTURE_FORMAT},
                                      {0, IDC_CAPTURE_BROWSE}};
} // namespace
bool SettingsWindow::ReadForms() {
    auto read = [&](int tab, const auto& form, auto& draft) {
        auto page = pages[tab];
        if (!page)
            return true;
        std::wstring error;
        int          id = form.Read(page, draft, error);
        SetDlgItemTextW(page, IDC_FORM_ERROR, error.c_str());
        if (!id)
            return true;
        Select(tab);
        auto input = GetDlgItem(page, id);
        SetFocus(input);
        if (id == IDC_CAPTURE_FORMAT)
            SendMessageW(input, CB_SETEDITSEL, 0, MAKELPARAM(0, -1));
        else
            SendMessageW(input, EM_SETSEL, 0, -1);
        return false;
    };
    return read(AppearancePage, panelForm, edit.draft.config.panel) && read(CapturePage, captureForm, edit.capture);
}
bool SettingsWindow::Apply(bool closing) {
    if (!ApplyGroupEdit() || !ReadForms())
        return false;
    if (fold)
        edit.draft.config.foldIcons = Button_GetCheck(fold) == BST_CHECKED;
    std::wstring error;
    using Result = SettingsDraft::Result;
    auto result  = edit.Apply(session->rules, DebugLog::enabled.load(), session->profilePath, session->root, error);
    if (result == Result::InvalidCapture || result == Result::SaveFailed) {
        if (result == Result::InvalidCapture) {
            Select(CapturePage);
            SetDlgItemTextW(pages[CapturePage], IDC_FORM_ERROR, error.c_str());
        } else
            MessageBoxW(window, error.c_str(), L"未能应用设置", MB_ICONERROR);
        return false;
    }
    if (result == Result::RefreshTray) {
        edit.plugins.Groups()->refresh(*session, !session->rules.config.foldIcons);
        edit.draft = session->rules;
        if (!closing)
            Fill();
    }
    return true;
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
    if (message == WM_HSCROLL && page == state->pages[AppearancePage])
        return panelForm.Scroll(page, (HWND)l);
    if (message == WM_CTLCOLORSTATIC && (page == state->pages[AppearancePage] || page == state->pages[CapturePage])) {
        HIGHCONTRASTW contrast{sizeof(contrast)};
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && !(contrast.dwFlags & HCF_HIGHCONTRASTON)) {
            auto brush = DefWindowProcW(page, message, w, l);
            int  id    = GetDlgCtrlID((HWND)l);
            if (id == IDC_FORM_TITLE || id == IDC_FORM_NOTE || id == IDC_FORM_ERROR)
                SetTextColor((HDC)w, id == IDC_FORM_ERROR ? RGB(166, 40, 35) : id == IDC_FORM_TITLE ? RGB(18, 106, 91) : RGB(75, 88, 99));
            return brush;
        }
    }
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
    if (!state->list || header.hwndFrom != state->list)
        return FALSE;
    if (header.code == LVN_GETINFOTIPW)
        state->edit.plugins.Groups()->tip(l, state->edit.icons, true);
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
    if (page == pages[CapturePage] && captureForm.Browse(page, w, GetModuleHandleW(nullptr), IDD_FOLDER))
        return TRUE;
    // 按控件和通知组合分派，焦点改变不会标记为编辑。
    switch (w) {
    case IDC_ICON_DETAILS:
        if (auto groups = edit.plugins.Groups())
            groups->details(edit.Editor(*session), window, ListView_GetNextItem(list, -1, LVNI_SELECTED));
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
        if (!ApplyGroupEdit() || !pages[GroupsPage] || !edit.plugins.Groups()->manage(edit.Editor(*session), window))
            return TRUE;
        Fill();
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
        break;
    default:
        if (page == pages[AppearancePage] || page == pages[CapturePage]) {
            bool changed = page == pages[AppearancePage] ? panelForm.Changed(page, w) : captureForm.Changed(page, w);
            if (!changed)
                return FALSE;
            if (LOWORD(w) == IDC_CAPTURE_FORMAT) {
                auto box = GetDlgItem(page, IDC_CAPTURE_FORMAT);
                if (HIWORD(w) == CBN_SELCHANGE)
                    ComboBox_SetCurSel(box, ComboBox_GetCurSel(box));
                PreviewName(page, captureForm.Text(box));
            }
            SetDlgItemTextW(page, IDC_FORM_ERROR, L"");
        } else if (HIWORD(w) != EN_CHANGE)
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
    return tg::win32::FitToWorkArea(work, position ? x : work.left + 40, position ? y : work.top + 40, width, height);
}
void SettingsWindow::ReloadForm(int tab, const Config::Node& plugin) {
    auto page = pages[tab];
    if (!page)
        return;
    filling = true;
    if (tab == CapturePage) {
        edit.baseline[L"plugins"][L"capture"] = plugin;
        edit.capture                          = edit.plugins.Capture()->preferences();
        captureForm.Load(page, edit.capture);
        PreviewName(page, edit.capture.format);
    } else {
        edit.baseline[L"plugins"][L"groups"][L"panel"] = plugin.At(L"panel");
        edit.draft.config.panel                        = session->rules.config.panel;
        panelForm.Load(page, edit.draft.config.panel);
    }
    SetDlgItemTextW(page, IDC_FORM_ERROR, L"");
    filling = false;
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
        if (auto page = pages[AppearancePage])
            panelForm.Load(page, edit.draft.config.panel);
        if (auto page = pages[CapturePage]) {
            captureForm.Load(page, edit.capture);
            PreviewName(page, edit.capture.format);
        }
    }
    if (pages[GroupsPage])
        Fill();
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
    const bool groupsEnabled = edit.plugins.Groups() != nullptr;
    const bool visible[]     = {groupsEnabled, groupsEnabled, edit.plugins.Capture() != nullptr, groupsEnabled, edit.plugins.Wallpaper() != nullptr,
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
    auto available = [](HWND page, std::wstring_view key) {
        auto& view = *(SettingsWindow*)GetWindowLongPtrW(page, GWLP_USERDATA);
        return key == L"capture" && view.pages[CapturePage] != nullptr;
    };
    if ((pages[AppearancePage] && !panelForm.Create(pages[AppearancePage], 40, available)) ||
        (pages[CapturePage] && !captureForm.Create(pages[CapturePage], 40))) {
        tray.LogError(L"无法创建设置控件");
        DestroyWindow(window);
        return false;
    }
    for (auto page : {pages[AppearancePage], pages[CapturePage]}) {
        if (!page)
            continue;
        LOGFONTW font{};
        if (!heading && GetObjectW((HFONT)SendMessageW(page, WM_GETFONT, 0, 0), sizeof(font), &font)) {
            font.lfWeight = FW_SEMIBOLD;
            font.lfHeight = MulDiv(font.lfHeight, 4, 3);
            heading       = CreateFontIndirectW(&font);
        }
        if (heading)
            SendDlgItemMessageW(page, IDC_FORM_TITLE, WM_SETFONT, (WPARAM)(HGDIOBJ)heading, TRUE);
    }
    auto groups = pages[GroupsPage], advanced = pages[AdvancedPage];
    if (groups) {
        list  = GetDlgItem(groups, IDC_ICON_LIST);
        group = GetDlgItem(groups, IDC_GROUP);
        scope = GetDlgItem(groups, IDC_SCOPE);
        match = GetDlgItem(advanced, IDC_MATCH);
        fold  = GetDlgItem(advanced, IDC_FOLD);
        tg::win32::InitColumns(list, {{L"图标", 58}, {L"分组", 22}, {L"状态", 20}});
        SendMessageW(group, CB_LIMITTEXT, 100, 0);
        SendMessageW(group, CB_SETCUEBANNER, 0, (LPARAM)L"选择或输入组名");
        for (auto text : {L"仅选中的图标", L"同一路径的所有图标", L"同一程序名的所有图标"})
            ComboBox_AddString(scope, text);
        ComboBox_SetCurSel(scope, 0);
        for (auto text : {L"路径 + 窗口类别 + 图标编号", L"路径 + 图标编号", L"路径 + 窗口类别 + 提示文字", L"自动 · 优先使用完整路径，冲突时细分"})
            ComboBox_AddString(match, text);
        if (!edit.plugins.Offers(IDC_RESOURCES))
            ShowWindow(GetDlgItem(advanced, IDC_RESOURCES), SW_HIDE);
    }
    if (!edit.plugins.Offers(IDC_CHECK_UPDATE))
        ShowWindow(GetDlgItem(pages[AboutPage], IDC_CHECK_UPDATE), SW_HIDE);
    for (int size : {ICON_BIG, ICON_SMALL})
        SendMessageW(window, WM_SETICON, size, (LPARAM)(HICON)icon);
    Reload();
    RECT placement = Placement();
    SetWindowPos(window, nullptr, placement.left, placement.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    if (auto capture = pages[CapturePage]) {
        for (auto id : {IDC_CAPTURE_NOW, IDC_CAPTURE_FOLDER})
            SetWindowPos(GetDlgItem(capture, id), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetDlgItemTextW(capture, IDC_CAPTURE_STATUS, edit.plugins.Capture()->status(false).c_str());
        SetTimer(window, 1, 1000, nullptr);
    }
    SetDlgItemTextW(pages[AboutPage], IDC_ABOUT_VERSION, L"TrayGroups " TRAYGROUPS_VERSION_W);
    return true;
}
