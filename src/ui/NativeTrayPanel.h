#pragma once
#include "UiStyle.h"
// 图像列表持有像素，面板快照保留提示和原图标身份，后台刷新时两者均可继续使用。
static const UINT CaptureStatusControl = IDC_UI_SUBTITLE, PopupStatusTimer = 2201;
static int        PanelPx(int value) {
    return MulDiv(value, app.panel.window ? GetDpiForWindow(app.panel.window) : 96, 96);
}
static std::wstring PanelCaption(const TrayItem& item, int cellWidth, bool unique) {
    auto label = FriendlyIconName(item);
    auto fits  = [&](const std::wstring& text) { return ListView_GetStringWidth(app.panel.list, text.c_str()) <= cellWidth - PanelPx(6); };
    if (fits(label))
        return label;
    // 长状态提示留给悬停。同一程序有多个图标时优先保留可区分的提示。
    auto split = std::min(label.find(L" - "), label.find(L": "));
    if (split != std::wstring::npos && split > 0)
        label.resize(split);
    if (fits(label))
        return label;
    if (unique && !item.process.empty()) {
        auto name = TrayPanel::ProcessName(item);
        if (name.size() >= 4 && fits(name))
            return name;
    }
    // 唯一图标可优先显示完整词，保留中英文混排名称的中文部分。
    for (auto space = label.rfind(L' '); unique && space != std::wstring::npos && space > 0; space = label.rfind(L' ', space - 1)) {
        auto prefix = label.substr(0, space), suffix = label.substr(space + 1);
        if (!suffix.empty() && suffix.front() >= 0x4e00 && suffix.front() <= 0x9fff && fits(suffix))
            return suffix;
        if (prefix.size() >= 4 && fits(prefix))
            return prefix;
    }
    // LVS_NOLABELWRAP 会让过长的文字覆盖相邻图标，在交给控件前按实际字体截断。
    size_t lo = 0, hi = label.size();
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (fits(label.substr(0, mid) + L"…"))
            lo = mid;
        else
            hi = mid - 1;
    }
    if (lo && IS_HIGH_SURROGATE(label[lo - 1]))
        --lo;
    return Trim(label.substr(0, lo)) + L"…";
}
// 图像列表复制像素后，扫描快照无需继续持有 HICON。系统默认图标仅借用。
static int AddDisplayIcon(UiStyle::IconPainter& painter, HIMAGELIST list, TrayItem& item) {
    auto image = std::move(item.image);
    if (!image && !item.path.empty()) {
        HICON extracted = nullptr;
        if (ExtractIconExW(item.path.c_str(), 0, nullptr, &extracted, 1))
            image = extracted;
    }
    return painter.Add(list, image ? (HICON)image : LoadIconW(nullptr, IDI_APPLICATION), GetSysColor(COLOR_WINDOW));
}
static POINT PanelAnchor() {
    POINT point = {};
    GetCursorPos(&point);
    return point;
}
static RECT PanelWorkArea(POINT point) {
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor);
    return monitor.rcWork;
}
static void SetIconTip(LPARAM data, const std::vector<TrayItem>& icons, bool includeProcess) {
    auto& tip = *(NMLVGETINFOTIPW*)data;
    if ((size_t)tip.iItem >= icons.size())
        return;
    auto& icon = icons[tip.iItem];
    auto  text = icon.tip.empty() ? icon.process : includeProcess ? icon.process + L"\r\n" + icon.tip : icon.tip;
    wcsncpy_s(tip.pszText, tip.cchTextMax, text.c_str(), _TRUNCATE);
}
static RECT TileRect(int index) {
    RECT rect = {};
    if (app.panel.list && ListView_GetItemRect(app.panel.list, index, &rect, LVIR_BOUNDS))
        MapWindowPoints(app.panel.list, app.panel.window, (POINT*)&rect, 2);
    return rect;
}
static void PerformTile(int tile, int action, bool keyboard = false) {
    if (tile < 0 || tile >= (int)app.panel.icons.size())
        return;
    TrayItem item = std::move(app.panel.icons[tile]);
    POINT    point;
    if (keyboard) {
        RECT rect = TileRect(tile);
        point     = {(rect.left + rect.right) / 2, rect.bottom};
        ClientToScreen(app.panel.window, &point);
    } else
        GetCursorPos(&point);
    ClosePopup();
    Forward(item, action, point);
}
static int CancelPendingClick(HWND window) {
    KillTimer(window, SingleTimer);
    return std::exchange(app.panel.pending, -1);
}
static LRESULT CALLBACK PanelControlProc(HWND control, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (message == WM_KEYDOWN) {
        if (w == VK_ESCAPE) {
            ClosePopup();
            return 0;
        }
        if (w == VK_TAB) {
            HWND next = GetNextDlgTabItem(app.panel.window, control, GetKeyState(VK_SHIFT) < 0);
            if (next)
                SetFocus(next);
            return 0;
        }
        if (control == app.panel.list && (w == VK_RETURN || w == VK_APPS || (w == VK_F10 && GetKeyState(VK_SHIFT) < 0))) {
            PerformTile(ListView_GetNextItem(app.panel.list, -1, LVNI_FOCUSED), w == VK_RETURN ? 0 : 2, true);
            return 0;
        }
        // 键盘移动、滚动后不能再触发旧位置待定的单击。
        if (control == app.panel.list) {
            CancelPendingClick(app.panel.window);
            if (w == VK_END || w == VK_HOME) {
                // 带边框的组视图只保证文字可见，选中框可能仍压在边框下。
                // 先让列表完成键盘选择，再将首尾行完整滚进客户区。
                auto result = DefSubclassProc(control, message, w, l);
                SendMessageW(control, WM_VSCROLL, w == VK_END ? SB_BOTTOM : SB_TOP, 0);
                return result;
            }
        }
    }
    if (control == app.panel.list && (message == WM_MOUSEWHEEL || message == WM_VSCROLL)) {
        CancelPendingClick(app.panel.window);
    }
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(control, PanelControlProc, id);
    return DefSubclassProc(control, message, w, l);
}
static LRESULT CALLBACK PopupProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NOTIFY && ((NMHDR*)l)->hwndFrom == app.panel.list) {
        auto* header = (NMHDR*)l;
        if (header->code == LVN_GETEMPTYMARKUP) {
            auto* empty    = (NMLVEMPTYMARKUP*)l;
            empty->dwFlags = EMF_CENTERED;
            wcscpy_s(empty->szMarkup, app.rules.config.foldIcons ? L"暂无已隐藏的分组图标。右键 T 打开设置。" : L"折叠已暂停，图标由 Windows 显示。");
            return TRUE;
        }
        if (header->code == LVN_GETINFOTIPW) {
            SetIconTip(l, app.panel.icons, false);
            return 0;
        }
        if (header->code == NM_CLICK || header->code == NM_DBLCLK || header->code == NM_RCLICK) {
            auto* click = (NMITEMACTIVATE*)l;
            CancelPendingClick(window);
            if (header->code == NM_CLICK && click->iItem >= 0) {
                app.panel.pending = click->iItem;
                SetTimer(window, SingleTimer, GetDoubleClickTime(), nullptr);
            } else if (header->code != NM_CLICK)
                PerformTile(click->iItem, header->code == NM_DBLCLK ? 1 : 2);
            return 0;
        }
    }
    if (message == WM_TIMER) {
        if (w == SingleTimer) {
            PerformTile(CancelPendingClick(window), 0);
        } else if (w == PopupStatusTimer)
            SetDlgItemTextW(window, CaptureStatusControl, CaptureTimer::StatusText(true).c_str());
        return 0;
    }
    if (message == WM_COMMAND) {
        UINT command = LOWORD(w);
        if (command == CaptureTimer::CaptureNowCommand || command == CaptureTimer::SettingsCommand || command == IDC_RESTORE_ALL) {
            ClosePopup();
            PostMessageW(app.window, WM_COMMAND, command, 0);
        }
        return 0;
    }
    if (message == WM_KEYDOWN && w == VK_ESCAPE) {
        ClosePopup();
        return 0;
    }
    if (message == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) {
        PostMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    }
    if (message == WM_DESTROY) {
        KillTimer(window, SingleTimer);
        KillTimer(window, PopupStatusTimer);
        ListView_SetImageList(app.panel.list, nullptr, LVSIL_NORMAL);
        app.panel.pending = -1;
        return 0;
    }
    if (message == WM_NCDESTROY && window == app.panel.window)
        app.panel = {};
    return DefWindowProcW(window, message, w, l);
}
static void OpenTrayPanel(POINT position = PanelAnchor()) {
    ClosePopup();
    const auto&                   popupOptions = app.rules.config.panel;
    auto                          model        = TrayPanel::Build(app.icons, app.rules.config);
    std::map<HWND, ToolbarReader> readers;
    std::map<std::wstring, int>   perPath;
    std::wstring                  trace;
    for (size_t n = 0; n < app.icons.size(); ++n) {
        auto& item = app.icons[n];
        ++perPath[item.path];
        const auto& row = model.rows[n];
        if (!row.Shown())
            item.image.Reset();
        if (DebugLog::enabled && (row.Shown() || item.pending || !item.group.empty() || (item.state & TBSTATE_HIDDEN))) {
            trace += L"\r\n  " + item.process + L" id=" + Number(item.id) + (row.Shown() ? L" show=" : L" skip=") + TrayPanel::Reason(row.status);
        }
    }
    RECT work        = PanelWorkArea(position);
    app.panel.window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, PopupClass, L"托盘分组", WS_POPUP | WS_BORDER | WS_CLIPCHILDREN,
                                       work.left + 8, work.top + 8, 420, 100, app.window, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!app.panel.window) {
        LogError(L"无法打开分组面板");
        return;
    }
    // T 面板可能在与主窗口不同的屏幕上弹出，按所在屏幕获取系统字体。
    app.panel.font = UiStyle::MessageFont(GetDpiForWindow(app.panel.window));
    auto font      = app.panel.font ? (HFONT)app.panel.font : app.font;
    int  width     = std::min(PanelPx(popupOptions.width), (int)(work.right - work.left - PanelPx(12)));
    int  gap = PanelPx(8), footer = popupOptions.showCapture ? PanelPx(48) : gap;
    int  maxHeight = work.bottom - work.top - PanelPx(12);
    int  rowHeight = PanelPx(popupOptions.iconSize + (popupOptions.showNames ? 31 : 18));
    // 先让系统列表在可用高度内完成排版，再按实际内容一次定位整个窗口。
    app.panel.list = UiStyle::Child(app.panel.window, WC_LISTVIEWW, L"分组图标",
                                    WS_TABSTOP | WS_BORDER | LVS_ICON | LVS_SINGLESEL | LVS_AUTOARRANGE | LVS_NOLABELWRAP | LVS_SHOWSELALWAYS |
                                        LVS_SHAREIMAGELISTS,
                                    gap, gap, width - 2 * gap, maxHeight - footer - gap, IDC_PANEL_ICONS, font);
    if (!app.panel.list) {
        ClosePopup();
        return;
    }
    ListView_SetExtendedListViewStyle(app.panel.list, LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    SetWindowTheme(app.panel.list, L"Explorer", nullptr);
    int                  size = PanelPx(popupOptions.iconSize);
    UiStyle::IconPainter painter(size, size);
    app.panel.images = ImageList_Create(size, size, ILC_COLOR24, (int)model.count, 4);
    ListView_SetImageList(app.panel.list, app.panel.images, LVSIL_NORMAL);
    RECT listClient = {};
    GetClientRect(app.panel.list, &listClient);
    int frame = maxHeight - footer - gap - listClient.bottom;
    // 系统组视图在两侧留边，预先留出滚动条宽度，避免缩短窗口时最后一列换行。
    int scroll    = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(app.panel.window));
    int cellWidth = (listClient.right - scroll - PanelPx(4)) / popupOptions.columns;
    ListView_SetIconSpacing(app.panel.list, cellWidth, rowHeight);
    ListView_EnableGroupView(app.panel.list, TRUE);
    app.panel.icons.reserve(model.count);
    for (size_t n = 0; n < model.groups.size(); ++n) {
        LVGROUP group{sizeof(group)};
        group.mask      = LVGF_HEADER | LVGF_GROUPID;
        group.iGroupId  = (int)n;
        auto title      = model.groups[n].name + L" (" + Number(model.groups[n].indices.size()) + L")";
        group.pszHeader = title.data();
        ListView_InsertGroup(app.panel.list, -1, &group);
        for (size_t source : model.groups[n].indices) {
            auto& icon  = app.icons[source];
            auto  label = popupOptions.showNames ? PanelCaption(icon, cellWidth, perPath[icon.path] == 1) : L"";
            if (!icon.image)
                readers.try_emplace(icon.toolbar, icon.toolbar).first->second.LoadImage(icon);
            int index = AddDisplayIcon(painter, app.panel.images, icon);
            if (UiStyle::Insert(app.panel.list, (int)app.panel.icons.size(), std::move(label), index >= 0 ? index : I_IMAGENONE, group.iGroupId) >=
                0) {
                app.panel.icons.push_back(icon);
                if (model.rows[source].status == TrayPanel::Status::Candidate)
                    TrayPanel::ApplyHint(app.panel.icons.back(), app.rules.config);
            }
        }
    }
    // 使用系统实际排版尺寸收紧面板，不用手工估算字体和组标题高度。
    int content = PanelPx(40);
    for (int n = 0; n < (int)app.panel.icons.size(); ++n) {
        RECT tile = {};
        if (ListView_GetItemRect(app.panel.list, n, &tile, LVIR_BOUNDS))
            content = std::max(content, (int)tile.bottom);
    }
    for (int n = 0; n < (int)model.groups.size(); ++n) {
        RECT header = {};
        if (ListView_GetGroupRect(app.panel.list, n, LVGGR_GROUP, &header))
            content = std::max(content, (int)header.bottom);
    }
    int  height = std::min(maxHeight, std::max(PanelPx(66), content + frame + PanelPx(3)) + footer + gap);
    RECT bounds = {0, 0, width, height};
    AdjustWindowRectExForDpi(&bounds, WS_POPUP | WS_BORDER, FALSE, WS_EX_TOOLWINDOW | WS_EX_TOPMOST, GetDpiForWindow(app.panel.window));
    int outerWidth = bounds.right - bounds.left, outerHeight = bounds.bottom - bounds.top;
    position.x = std::clamp((int)position.x - outerWidth / 2, (int)work.left, (int)work.right - outerWidth);
    position.y = std::clamp((int)position.y - outerHeight, (int)work.top, (int)work.bottom - outerHeight);
    SetWindowPos(app.panel.window, HWND_TOPMOST, position.x, position.y, outerWidth, outerHeight, 0);
    SetWindowPos(app.panel.list, nullptr, gap, gap, width - gap * 2, height - footer - gap, SWP_NOZORDER);
    if (popupOptions.showCapture) {
        int top = height - footer + PanelPx(6), space = PanelPx(6);
        int buttonWidth = std::min(PanelPx(82), (width - gap * 2 - PanelPx(102)) / 3 - space);
        int firstButton = width - gap - 3 * buttonWidth - 2 * space;
        UiStyle::Child(app.panel.window, L"STATIC", CaptureTimer::StatusText(true).c_str(), SS_LEFT | SS_NOPREFIX, gap, top,
                       firstButton - gap - space, PanelPx(38), CaptureStatusControl, font);
        const wchar_t* labels[]   = {L"立即截图", L"截图设置", L"恢复全部"};
        const UINT     commands[] = {CaptureTimer::CaptureNowCommand, CaptureTimer::SettingsCommand, IDC_RESTORE_ALL};
        for (int n = 0; n < 3; ++n) {
            HWND button = UiStyle::Child(app.panel.window, L"BUTTON", labels[n], WS_TABSTOP | BS_PUSHBUTTON, firstButton + n * (buttonWidth + space),
                                         top + PanelPx(4), buttonWidth, PanelPx(26), commands[n], font);
            SetWindowSubclass(button, PanelControlProc, 1, 0);
        }
        SetTimer(app.panel.window, PopupStatusTimer, 1000, nullptr);
    }
    SetWindowSubclass(app.panel.list, PanelControlProc, 1, 0);
    ShowWindow(app.panel.window, SW_SHOWNORMAL);
    SetForegroundWindow(app.panel.window);
    SetFocus(app.panel.list);
    DebugLog::Write(L"POPUP native list groups=" + Number(model.groups.size()) + L" icons=" + Number(app.panel.icons.size()) + trace);
}
static void ShowGroups() {
    ClosePopup();
    Refresh();
    OpenTrayPanel();
}
