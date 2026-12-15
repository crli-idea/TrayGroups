// 主窗口私有设置页实现；布局定义在 resources/TrayGroups.rc。
// PropertySheet 管理分页和标准按钮；编辑副本只在应用时保存。
#pragma once
#include "TraySettingsIds.h"
#include "TrayInspector.h"
#include "UiStyle.h"
#include "WallpaperPage.h"
#include <uxtheme.h>

static TrayConfig::Settings settingsDraft;
static TrayIdentity::MatchState settingsMatchState;
static TrayIdentity::Matcher settingsMatcher(settingsDraft, settingsMatchState);
static constexpr int SettingsPageCount = 6;
static HWND settingsTabs = nullptr, settingsPages[SettingsPageCount] = {};
static CaptureTimer::Preferences captureDraft;
static int settingsWidth = 1000, settingsHeight = 680;

static std::wstring ControlText(HWND control) {
    wchar_t text[128] = {};
    GetWindowTextW(control, text, 128);
    return Trim(text);
}
static void FillGroupChoices() {
    std::set<std::wstring> groups;
    for (const auto *rules : {&settingsDraft.assignments, &settingsDraft.pathAssignments,
                              &settingsDraft.programAssignments})
        for (const auto &rule : *rules)
            if (!rule.second.empty())
                groups.insert(rule.second);
    for (HWND combo : {groupEdit}) {
        auto text = ControlText(combo);
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (const auto &group : groups)
            SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)group.c_str());
        SetWindowTextW(combo, text.c_str());
    }
}
static void SelectComboText(HWND combo) {
    int row = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (row >= 0) {
        wchar_t text[128];
        SendMessageW(combo, CB_GETLBTEXT, row, (LPARAM)text);
        SetWindowTextW(combo, text);
    }
}
static const wchar_t *VisibilityLabel(const TrayItem &item, TrayPanel::Status status) {
    using TrayPanel::Status;
    switch (status) {
    case Status::Registered:
        return L"已折叠";
    case Status::Callback:
        return L"仅在面板";
    case Status::Candidate:
        return L"面板候选";
    case Status::Pending:
        return L"待确认";
    case Status::NoCallback:
        return L"无可用回调";
    case Status::NoRule:
        return item.state & TBSTATE_HIDDEN ? L"系统已隐藏" : L"未分组";
    case Status::Visible:
        if (!settingsDraft.foldIcons)
            return L"已暂停";
        return item.addressKnown ? L"仍在托盘" : L"待核验";
    }
    return L"";
}
static void ShowAssignments() {
    size_t folded = 0, pending = 0;
    for (size_t n = 0; n < settingsItems.size(); ++n) {
        const auto &icon = settingsItems[n];
        auto row = TrayPanel::Decide(icon, settingsDraft);
        folded += row.Shown();
        pending += icon.pending;
        ListView_SetItemText(listWindow, n, 1,
                             (LPWSTR)(row.group.empty() ? L"—" : row.group.c_str()));
        ListView_SetItemText(listWindow, n, 2, (LPWSTR)VisibilityLabel(icon, row.status));
    }
    auto summary = Number(settingsItems.size()) + L" 个图标   ·   T 面板 " + Number(folded);
    if (pending)
        summary += L"   ·   待确认 " + Number(pending);
    SetDlgItemTextW(settingsPages[0], IDC_UI_SUBTITLE, summary.c_str());
}
static void FillSettings() {
    fillingSettings = true;
    SendMessageW(listWindow, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(listWindow);
    FreeItems(settingsItems);
    auto scan = ReadTray();
    settingsMatcher.ResolveGroups(scan);
    TrayPanel::ResolveHints(scan, settingsDraft, items, ExplorerProbe());
    for (size_t index : TrayPanel::DisplayOrder(TrayPanel::Build(scan, settingsDraft)))
        settingsItems.push_back(std::move(scan[index]));
    if (settingsImages) {
        ListView_SetImageList(listWindow, nullptr, LVSIL_SMALL);
        ImageList_Destroy(settingsImages);
    }
    // 系统列表按图像高度排版。将图标居中画入带留白的行，避免相邻图标贴在一起。
    int cell = UiStyle::Scale(settingsWindow, 36), size = UiStyle::Scale(settingsWindow, 20);
    UiStyle::IconPainter painter(cell, size);
    settingsImages = ImageList_Create(cell, cell, ILC_COLOR24, (int)settingsItems.size() + 1, 4);
    ListView_SetImageList(listWindow, settingsImages, LVSIL_SMALL);
    for (size_t n = 0; n < settingsItems.size(); n++) {
        auto &i = settingsItems[n];
        ResolveDisplayImage(i);
        int image = painter.Add(settingsImages, i.image, n % 2 ? UiStyle::Subtle : UiStyle::White);
        i.image.Reset();
        LVITEMW row = {};
        row.mask = LVIF_TEXT | LVIF_IMAGE;
        row.iItem = (int)n;
        row.iImage = image;
        auto label = FriendlyIconName(i);
        row.pszText = label.data();
        ListView_InsertItem(listWindow, &row);
    }
    ShowAssignments();
    SendMessageW(listWindow, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(listWindow, nullptr, TRUE);
    FillGroupChoices();
    SendMessageW(matchEdit, CB_SETCURSEL,
                 settingsDraft.iconMatch == L"path-guid"        ? 3
                 : settingsDraft.iconMatch == L"path-id"        ? 1
                 : settingsDraft.iconMatch == L"path-class-tip" ? 2
                                                                : 0,
                 0);
    SendMessageW(foldCheck, BM_SETCHECK, settingsDraft.foldIcons ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(groupEdit, L"");
    groupEditing = false;
    fillingSettings = false;
}
static bool ApplyGroupEdit() {
    int row = -1;
    wchar_t text[128];
    GetWindowTextW(groupEdit, text, 128);
    std::wstring group = Trim(text);
    int scope = (int)SendMessageW(scopeEdit, CB_GETCURSEL, 0, 0),
        match = (int)SendMessageW(matchEdit, CB_GETCURSEL, 0, 0);
    settingsDraft.iconMatch = match == 3   ? L"path-guid"
                              : match == 1 ? L"path-id"
                              : match == 2 ? L"path-class-tip"
                                           : L"path-class-id";
    std::vector<int> selected;
    while ((row = ListView_GetNextItem(listWindow, row, LVNI_SELECTED)) != -1)
        selected.push_back(row);
    if (scope == 1)
        for (int n : selected)
            if (settingsItems[n].path.empty()) {
                MessageBoxW(settingsWindow, L"无法读取该图标的程序路径。", L"无法按路径匹配",
                            MB_ICONWARNING);
                return false;
            }
    std::map<int, std::wstring> keys;
    if (scope <= 0 && !selected.empty()) {
        auto live = ReadTray(false);
        for (int n : selected) {
            const auto &old = settingsItems[n];
            const auto &mode = settingsDraft.iconMatch;
            keys[n] = TrayIdentity::AssignmentKey(old, mode, settingsItems);
            if (old.owner && (keys[n] != TrayIdentity::AssignmentKey(old, mode, live) ||
                              std::none_of(live.begin(), live.end(), [&](const TrayItem &item) {
                                  return SameRuntime(old, item) &&
                                         IconKey(item, mode) == IconKey(old, mode);
                              }))) {
                MessageBoxW(settingsWindow, L"图标已变化，请重新打开设置后再选择。", L"请重新选择",
                            MB_ICONWARNING);
                return false;
            }
            if (keys[n].empty()) {
                MessageBoxW(settingsWindow, L"无法唯一区分图标，请更换识别方式或选择其他作用范围。",
                            L"无法单独匹配", MB_ICONWARNING);
                return false;
            }
        }
    }
    for (int n : selected) {
        auto &selectedItem = settingsItems[n];
        std::wstring path = Lower(selectedItem.path), program = Lower(selectedItem.process);
        if (scope <= 0) {
            for (const auto &old :
                 TrayIdentity::CandidateKeys(selectedItem, settingsDraft.iconMatch))
                settingsMatcher.ForgetRule(old);
            const auto &key = keys.at(n);
            settingsDraft.assignments[key] = group;
            if (selectedItem.runtime.Valid())
                settingsMatchState.ruleBindings[key] = selectedItem.runtime;
        } else {
            for (auto it = settingsDraft.assignments.begin();
                 it != settingsDraft.assignments.end();) {
                std::wstring savedPath = RulePath(it->first);
                if (scope == 1 ? savedPath == path : FileName(savedPath) == program) {
                    settingsMatchState.pendingRules.erase(it->first);
                    settingsMatchState.ruleBindings.erase(it->first);
                    it = settingsDraft.assignments.erase(it);
                } else
                    ++it;
            }
            if (scope == 1)
                settingsDraft.pathAssignments[path] = group;
            else {
                for (auto it = settingsDraft.pathAssignments.begin();
                     it != settingsDraft.pathAssignments.end();)
                    if (FileName(it->first) == program)
                        it = settingsDraft.pathAssignments.erase(it);
                    else
                        ++it;
                settingsDraft.programAssignments[program] = group;
            }
        }
    }
    settingsMatcher.ResolveGroups(settingsItems);
    TrayPanel::ResolveHints(settingsItems, settingsDraft, items, ExplorerProbe());
    ShowAssignments();
    groupEditing = false;
    return true;
}
static void SelectSettingsPage(int page) {
    if (settingsWindow && page >= 0 && page < SettingsPageCount)
        PropSheet_SetCurSel(settingsWindow, nullptr, page);
}
static void SettingsChanged() {
    if (!fillingSettings && settingsWindow && settingsPages[0])
        PropSheet_Changed(settingsWindow, settingsPages[0]);
}
static bool ReadNumber(HWND page, int id, unsigned minimum, unsigned maximum, int &value) {
    BOOL valid = FALSE;
    UINT number = GetDlgItemInt(page, id, &valid, FALSE);
    if (!valid || number < minimum || number > maximum) {
        SelectSettingsPage(page == settingsPages[1] ? 1 : 2);
        SetFocus(GetDlgItem(page, id));
        MessageBoxW(settingsWindow, L"请输入说明范围内的整数。", L"数值无效", MB_ICONWARNING);
        return false;
    }
    value = (int)number;
    return true;
}
static bool ReadCaptureDraft(CaptureTimer::Preferences &value) {
    wchar_t directory[32768] = {}, format[256] = {};
    GetDlgItemTextW(settingsPages[2], IDC_CAPTURE_DIRECTORY, directory, 32768);
    GetDlgItemTextW(settingsPages[2], IDC_CAPTURE_FORMAT, format, 256);
    value.directory = Trim(directory);
    value.format = Trim(format);
    int interval = 10;
    if (!ReadNumber(settingsPages[2], IDC_CAPTURE_INTERVAL, 1, 1440, interval))
        return false;
    value.intervalMinutes = (unsigned)interval;
    return true;
}
static bool ApplySettings(HWND h, bool closing) {
    if (groupEditing && !ApplyGroupEdit())
        return false;
    int mode = (int)SendMessageW(matchEdit, CB_GETCURSEL, 0, 0);
    settingsDraft.iconMatch = mode == 3   ? L"path-guid"
                              : mode == 1 ? L"path-id"
                              : mode == 2 ? L"path-class-tip"
                                          : L"path-class-id";
    settingsDraft.foldIcons = SendMessageW(foldCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (!ReadNumber(settingsPages[1], IDC_PANEL_WIDTH, 340, 600, settingsDraft.panel.width) ||
        !ReadNumber(settingsPages[1], IDC_PANEL_ICON_SIZE, 20, 44, settingsDraft.panel.iconSize) ||
        !ReadNumber(settingsPages[1], IDC_PANEL_COLUMNS, 3, 6, settingsDraft.panel.columns))
        return false;
    settingsDraft.panel.showNames =
        IsDlgButtonChecked(settingsPages[1], IDC_PANEL_NAMES) == BST_CHECKED;
    settingsDraft.panel.showCapture =
        IsDlgButtonChecked(settingsPages[1], IDC_PANEL_CAPTURE) == BST_CHECKED;
    CaptureTimer::Preferences capture;
    if (!ReadCaptureDraft(capture))
        return false;
    bool captureChanged = capture.directory != captureDraft.directory ||
                          capture.format != captureDraft.format ||
                          capture.intervalMinutes != captureDraft.intervalMinutes;
    std::wstring error;
    if (captureChanged && !CaptureTimer::ValidatePreferences(capture, error)) {
        SelectSettingsPage(2);
        MessageBoxW(h, error.c_str(), L"截图设置无效", MB_ICONWARNING);
        return false;
    }
    bool groupingChanged = settingsDraft.iconMatch != settingsConfig.iconMatch ||
                           settingsDraft.foldIcons != settingsConfig.foldIcons ||
                           settingsDraft.assignments != settingsConfig.assignments ||
                           settingsDraft.pathAssignments != settingsConfig.pathAssignments ||
                           settingsDraft.programAssignments != settingsConfig.programAssignments;
    bool bindingsChanged = settingsMatchState.ruleBindings != matchState.ruleBindings ||
                           settingsMatchState.pendingRules != matchState.pendingRules;
    const auto &panel = settingsDraft.panel;
    const auto &oldPanel = settingsConfig.panel;
    bool configChanged = groupingChanged || panel.width != oldPanel.width ||
                         panel.iconSize != oldPanel.iconSize || panel.columns != oldPanel.columns ||
                         panel.showNames != oldPanel.showNames ||
                         panel.showCapture != oldPanel.showCapture;
    settingsDraft.settingsX = settingsConfig.settingsX;
    settingsDraft.settingsY = settingsConfig.settingsY;
    settingsDraft.haveSettingsPosition = settingsConfig.haveSettingsPosition;
    settingsDraft.debugLogging = DebugLog::enabled.load();
    if (configChanged && !settingsDraft.Save(configPath)) {
        MessageBoxW(h, L"配置保存失败，尚未应用。", L"TrayGroups", MB_ICONERROR);
        return false;
    }
    // 两份配置分别原子写入；截图配置失败时回滚分组配置，避免部分应用。
    if (captureChanged && !CaptureTimer::SavePreferences(capture, error)) {
        if (configChanged && !settingsConfig.Save(configPath))
            error += L"\n分组配置回滚失败，请检查目录权限。";
        MessageBoxW(h, error.c_str(), L"未能应用", MB_ICONERROR);
        return false;
    }
    if (!WallpaperPage::Apply(settingsPages[4], error)) {
        if (configChanged && !settingsConfig.Save(configPath))
            error += L"\n分组配置回滚失败。";
        if (captureChanged) {
            std::wstring captureError;
            if (!CaptureTimer::SavePreferences(captureDraft, captureError))
                error += L"\n截图配置回滚失败：" + captureError;
        }
        SelectSettingsPage(4);
        MessageBoxW(h, error.c_str(), L"壁纸未能应用", MB_ICONERROR);
        return false;
    }
    captureDraft = capture;
    if (configChanged)
        settingsConfig = settingsDraft;
    if (groupingChanged || bindingsChanged) {
        matchState = settingsMatchState;
        Refresh(true);
        settingsMatchState = matchState;
        if (!closing)
            FillSettings();
    }
    for (HWND page : settingsPages)
        PropSheet_UnChanged(h, page);
    return true;
}
static INT_PTR SettingsCommands(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_COMMAND) {
        int id = LOWORD(w), event = HIWORD(w);
        if (id == IDC_ICON_DETAILS) {
            int row = ListView_GetNextItem(listWindow, -1, LVNI_SELECTED);
            if (row >= 0 && row < (int)settingsItems.size()) {
                auto live = ReadTray(false);
                TrayPanel::ResolveHints(live, settingsConfig, items, ExplorerProbe());
                auto current = std::find_if(live.begin(), live.end(), [&](const TrayItem &i) {
                    return SameRuntime(i, settingsItems[row]);
                });
                if (current != live.end()) {
                    TrayPanel::ApplyHint(*current, settingsConfig);
                    TrayInspector::ShowIcon(h, *current, settingsConfig.iconMatch,
                                            settingsConfig.foldIcons);
                } else
                    MessageBoxW(h, L"图标已退出或重建，请重新打开设置刷新列表。", L"图标详情",
                                MB_ICONINFORMATION);
            } else
                MessageBoxW(h, L"请先选择一个图标。", L"图标详情", MB_ICONINFORMATION);
            return TRUE;
        }
        if (id == IDC_MANAGE_RULES) {
            if (groupEditing && !ApplyGroupEdit())
                return TRUE;
            if (TrayInspector::ManageRules(h, settingsDraft, settingsMatchState, ReadTray)) {
                FillSettings();
                SettingsChanged();
            }
            return TRUE;
        }
        if (id == IDC_GROUP && (event == CBN_EDITCHANGE || event == CBN_SELCHANGE)) {
            if (!fillingSettings) {
                if (event == CBN_SELCHANGE)
                    SelectComboText(groupEdit);
                groupEditing = true;
            }
            return TRUE;
        }
        if (id == IDC_UNGROUP) {
            SetWindowTextW(groupEdit, L"");
            ApplyGroupEdit();
            return TRUE;
        }
        if (id == IDC_RESOURCES) {
            ShowResources();
            return TRUE;
        }
        if (id == IDC_RESTORE_ALL) {
            PostMessageW(mainWindow, RestoreAllApp, 0, 0);
            return TRUE;
        }
        if (id == IDC_CAPTURE_NOW || id == IDC_CAPTURE_FOLDER) {
            CaptureTimer::HandleMenu(id == IDC_CAPTURE_NOW ? CaptureTimer::CaptureNowCommand
                                                           : CaptureTimer::FolderCommand);
            return TRUE;
        }
    }
    if (msg == WM_NOTIFY) {
        NMHDR *n = (NMHDR *)l;
        if (n->hwndFrom == listWindow && n->code == LVN_GETINFOTIPW) {
            auto *tip = (NMLVGETINFOTIPW *)l;
            if (tip->iItem >= 0 && tip->iItem < (int)settingsItems.size()) {
                const auto &icon = settingsItems[tip->iItem];
                auto text = icon.tip.empty() ? icon.process : icon.process + L"\r\n" + icon.tip;
                wcsncpy_s(tip->pszText, tip->cchTextMax, text.c_str(), _TRUNCATE);
            }
            return TRUE;
        }
        if (n->hwndFrom == listWindow && n->code == LVN_ITEMCHANGED && !fillingSettings &&
            !groupEditing) {
            auto change = (NMLISTVIEW *)l;
            if ((change->uChanged & LVIF_STATE) &&
                ((change->uNewState ^ change->uOldState) & LVIS_SELECTED) &&
                (change->uNewState & LVIS_SELECTED)) {
                int row = change->iItem;
                if (row >= 0 && row < (int)settingsItems.size())
                    SetWindowTextW(
                        groupEdit,
                        TrayPanel::Decide(settingsItems[row], settingsDraft).group.c_str());
            }
        }
        return n->hwndFrom == listWindow;
    }
    return FALSE;
}
// 系统属性页先创建全部页面，以便应用时集中验证并提交编辑副本。
static INT_PTR CALLBACK SettingsPageProc(HWND page, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        auto *descriptor = (PROPSHEETPAGEW *)l;
        settingsPages[descriptor->lParam] = page;
        EnableThemeDialogTexture(page, ETDT_ENABLETAB);
        return TRUE;
    }
    // 壁纸页自行区分用户编辑与内部刷新，不能把刷新文本误记为全局草稿修改。
    if (page == settingsPages[4] && (message == WM_COMMAND || message == WM_DESTROY))
        return WallpaperPage::Handle(page, message, w, l);
    if (message == WM_NOTIFY) {
        auto *header = (NMHDR *)l;
        if (page == settingsPages[4] && header->code == PSN_SETACTIVE)
            WallpaperPage::Initialize(page, baseDir);
        if (header->code == PSN_APPLY) {
            auto *notification = reinterpret_cast<const PSHNOTIFY *>(l);
            bool success = page != settingsPages[0] ||
                           ApplySettings(settingsWindow, notification->lParam != 0);
            SetWindowLongPtrW(page, DWLP_MSGRESULT,
                              success ? PSNRET_NOERROR : PSNRET_INVALID_NOCHANGEPAGE);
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
            (event == BN_CLICKED && (id == IDC_FOLD || id == IDC_PANEL_NAMES ||
                                     id == IDC_PANEL_CAPTURE || id == IDC_UNGROUP)))
            SettingsChanged();
    }
    if (message == WM_COMMAND || message == WM_NOTIFY)
        return SettingsCommands(settingsWindow, message, w, l);
    return FALSE;
}
static LRESULT CALLBACK SettingsSheetProc(HWND window, UINT message, WPARAM w, LPARAM l,
                                          UINT_PTR id, DWORD_PTR) {
    // 这些页面没有取消确认；关闭与取消均丢弃草稿并立即释放无模式窗口。
    if (message == WM_CLOSE || (message == WM_SYSCOMMAND && (w & 0xfff0) == SC_CLOSE) ||
        (message == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        DestroyWindow(window);
        return 0;
    }
    if (message == WM_TIMER && w == 1) {
        SetDlgItemTextW(settingsPages[2], IDC_CAPTURE_STATUS, CaptureTimer::StatusText().c_str());
        return 0;
    }
    if (message == WM_EXITSIZEMOVE)
        RememberSettingsPosition(window);
    if (message == WM_DISPLAYCHANGE) {
        WallpaperPage::Refresh(settingsPages[4]);
    }
    if (message == WM_NCDESTROY) {
        KillTimer(window, 1);
        RememberSettingsPosition(window);
        RemoveWindowSubclass(window, SettingsSheetProc, id);
        auto result = DefSubclassProc(window, message, w, l);
        settingsWindow = nullptr;
        settingsTabs = nullptr;
        for (auto &page : settingsPages)
            page = nullptr;
        listWindow = nullptr;
        if (settingsImages)
            ImageList_Destroy(settingsImages);
        settingsImages = nullptr;
        FreeItems(settingsItems);
        LoadSettings();
        return result;
    }
    if ((message == WM_COMMAND && LOWORD(w) != IDC_APPLY && LOWORD(w) != IDOK &&
         LOWORD(w) != IDCANCEL) ||
        (message == WM_NOTIFY && ((NMHDR *)l)->hwndFrom == listWindow)) {
        if (SettingsCommands(window, message, w, l))
            return TRUE;
    }
    auto result = DefSubclassProc(window, message, w, l);
    // 无模式 PropertySheet 在确定/取消后需要宿主销毁，不遗留空白窗口。
    if (!fillingSettings && (message == WM_COMMAND || message == WM_CLOSE) && IsWindow(window) &&
        !PropSheet_GetCurrentPageHwnd(window))
        DestroyWindow(window);
    return result;
}
// 无模式属性页也可能在预处理键盘/系统消息时结束；所有消息入口共用销毁检查。
static bool ProcessSettingsMessage(MSG &message) {
    HWND window = settingsWindow;
    if (!window)
        return false;
    bool handled = PropSheet_IsDialogMessage(window, &message) != FALSE;
    if (IsWindow(window) && !PropSheet_GetCurrentPageHwnd(window))
        DestroyWindow(window);
    return handled;
}
static int CALLBACK SettingsSheetCallback(HWND window, UINT message, LPARAM) {
    if (message == PSCB_INITIALIZED) {
        settingsWindow = window;
        SetWindowSubclass(window, SettingsSheetProc, 1, 0);
    }
    return 0;
}
static RECT SettingsRect() {
    RECT desired = {settingsDraft.settingsX, settingsDraft.settingsY,
                    settingsDraft.settingsX + settingsWidth,
                    settingsDraft.settingsY + settingsHeight};
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromRect(&desired, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT work = monitor.rcWork;
    int x = settingsDraft.haveSettingsPosition ? settingsDraft.settingsX : work.left + 40,
        y = settingsDraft.haveSettingsPosition ? settingsDraft.settingsY : work.top + 40;
    x = std::max((int)work.left, std::min(x, (int)work.right - settingsWidth));
    y = std::max((int)work.top, std::min(y, (int)work.bottom - settingsHeight));
    return RECT{x, y, x + settingsWidth, y + settingsHeight};
}
static void FillPanelSettings() {
    SetDlgItemInt(settingsPages[1], IDC_PANEL_WIDTH, settingsDraft.panel.width, FALSE);
    SetDlgItemInt(settingsPages[1], IDC_PANEL_ICON_SIZE, settingsDraft.panel.iconSize, FALSE);
    SetDlgItemInt(settingsPages[1], IDC_PANEL_COLUMNS, settingsDraft.panel.columns, FALSE);
    CheckDlgButton(settingsPages[1], IDC_PANEL_NAMES,
                   settingsDraft.panel.showNames ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(settingsPages[1], IDC_PANEL_CAPTURE,
                   settingsDraft.panel.showCapture ? BST_CHECKED : BST_UNCHECKED);
}

static void ReloadSettingsPage() {
    if (!settingsWindow)
        return;
    settingsDraft = settingsConfig;
    settingsMatchState = matchState;
    FillSettings();
    fillingSettings = true;
    FillPanelSettings();
    fillingSettings = false;
}

static void ShowSettings(int page) {
    ClosePopup();
    if (settingsWindow && IsWindow(settingsWindow)) {
        ShowWindow(settingsWindow, SW_RESTORE);
        SelectSettingsPage(page);
        SetForegroundWindow(settingsWindow);
        return;
    }
    settingsDraft = settingsConfig;
    settingsMatchState = matchState;
    captureDraft = CaptureTimer::GetPreferences();
    fillingSettings = true;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    const int templates[] = {IDD_GROUPS,   IDD_APPEARANCE, IDD_CAPTURE,
                             IDD_ADVANCED, IDD_WALLPAPER,  IDD_ABOUT};
    PROPSHEETPAGEW pages[SettingsPageCount] = {};
    for (int n = 0; n < SettingsPageCount; ++n) {
        pages[n].dwSize = sizeof(pages[n]);
        pages[n].dwFlags = PSP_PREMATURE;
        pages[n].hInstance = instance;
        pages[n].pszTemplate = MAKEINTRESOURCEW(templates[n]);
        pages[n].pfnDlgProc = SettingsPageProc;
        pages[n].lParam = n;
    }
    if (!appIcon)
        appIcon = MakeAppIcon();
    PROPSHEETHEADERW sheet = {};
    sheet.dwSize = sizeof(sheet);
    sheet.dwFlags =
        PSH_MODELESS | PSH_PROPSHEETPAGE | PSH_USECALLBACK | PSH_USEHICON | PSH_NOCONTEXTHELP;
    sheet.hInstance = instance;
    sheet.hIcon = appIcon;
    sheet.pszCaption = L"TrayGroups 设置";
    sheet.nPages = SettingsPageCount;
    sheet.nStartPage = std::clamp(page, 0, SettingsPageCount - 1);
    sheet.ppsp = pages;
    sheet.pfnCallback = SettingsSheetCallback;
    auto created = PropertySheetW(&sheet);
    if (created <= 0) {
        settingsWindow = nullptr;
        fillingSettings = false;
        LogError(L"设置属性页创建失败");
        return;
    }
    settingsWindow = (HWND)created;
    settingsTabs = PropSheet_GetTabControl(settingsWindow);
    auto group = settingsPages[0], advanced = settingsPages[3];
    listWindow = GetDlgItem(group, IDC_ICON_LIST);
    groupEdit = GetDlgItem(group, IDC_GROUP);
    scopeEdit = GetDlgItem(group, IDC_SCOPE);
    matchEdit = GetDlgItem(advanced, IDC_MATCH);
    foldCheck = GetDlgItem(advanced, IDC_FOLD);
    ListView_SetExtendedListViewStyle(listWindow,
                                      LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    UiStyle::Attach(settingsWindow);
    for (auto current : settingsPages)
        UiStyle::Attach(current);
    const wchar_t *titles[] = {L"图标", L"分组", L"状态"};
    RECT listRect;
    GetClientRect(listWindow, &listRect);
    int available =
        listRect.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(listWindow)) - 2;
    int widths[] = {55, 25, 20};
    for (int i = 0; i < (int)ARRAYSIZE(titles); i++) {
        LVCOLUMNW col = {};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (LPWSTR)titles[i];
        col.cx = widths[i] * available / 100;
        ListView_InsertColumn(listWindow, i, &col);
    }
    SetWindowTheme(listWindow, L"Explorer", nullptr);
    SendMessageW(groupEdit, CB_LIMITTEXT, 100, 0);
    SendMessageW(groupEdit, CB_SETCUEBANNER, 0, (LPARAM)L"选择或输入组名");
    for (auto text : {L"仅选中的图标（默认）", L"此完整路径的全部图标", L"此程序名的全部图标"})
        SendMessageW(scopeEdit, CB_ADDSTRING, 0, (LPARAM)text);
    SendMessageW(scopeEdit, CB_SETCURSEL, 0, 0);
    for (auto text : {L"路径 + 窗口类别 + 图标编号", L"路径 + 图标编号",
                      L"路径 + 窗口类别 + 提示文字", L"自动 · 优先使用完整路径，冲突时细分"})
        SendMessageW(matchEdit, CB_ADDSTRING, 0, (LPARAM)text);
    if (!appIcon)
        appIcon = MakeAppIcon();
    for (int size : {ICON_BIG, ICON_SMALL})
        SendMessageW(settingsWindow, WM_SETICON, size, (LPARAM)(HICON)appIcon);
    RECT bounds;
    GetWindowRect(settingsWindow, &bounds);
    settingsWidth = bounds.right - bounds.left;
    settingsHeight = bounds.bottom - bounds.top;
    RECT placement = SettingsRect();
    SetWindowPos(settingsWindow, nullptr, placement.left, placement.top, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER);
    FillSettings();
    fillingSettings = true;
    FillPanelSettings();
    SetDlgItemTextW(settingsPages[2], IDC_CAPTURE_DIRECTORY, captureDraft.directory.c_str());
    SetDlgItemTextW(settingsPages[2], IDC_CAPTURE_FORMAT, captureDraft.format.c_str());
    SetDlgItemInt(settingsPages[2], IDC_CAPTURE_INTERVAL, captureDraft.intervalMinutes, FALSE);
    SendDlgItemMessageW(settingsPages[2], IDC_CAPTURE_DIRECTORY, EM_SETLIMITTEXT, 32767, 0);
    SendDlgItemMessageW(settingsPages[2], IDC_CAPTURE_FORMAT, EM_SETLIMITTEXT, 255, 0);
    SendDlgItemMessageW(settingsPages[2], IDC_CAPTURE_INTERVAL, EM_SETLIMITTEXT, 4, 0);
    SetDlgItemTextW(settingsPages[2], IDC_CAPTURE_STATUS, CaptureTimer::StatusText().c_str());
    SetDlgItemTextW(settingsPages[5], IDC_ABOUT_VERSION,
                    L"TrayGroups " TRAYGROUPS_WIDEN(TRAYGROUPS_VERSION_TEXT));
    fillingSettings = false;
    for (HWND current : settingsPages)
        PropSheet_UnChanged(settingsWindow, current);
    SetTimer(settingsWindow, 1, 1000, nullptr);
    SelectSettingsPage(page);
    ShowWindow(settingsWindow, SW_RESTORE);
    SetForegroundWindow(settingsWindow);
}
