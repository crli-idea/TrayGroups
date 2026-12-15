#pragma once
#include "UiStyle.h"

// 图像列表持有像素，面板快照保留提示和原图标身份，后台刷新时两者均可继续使用。
static HWND popupList = nullptr;
static HIMAGELIST popupImages = nullptr;
static HFONT popupFont = nullptr;
static bool useGroupAccent = false;
static std::vector<TrayItem> popupIcons;
static TrayConfig::Panel popupOptions;
static const UINT CaptureStatusControl = IDC_UI_SUBTITLE, PopupStatusTimer = 2201;
static constexpr int PanelFooterHeight = 50;
static int PanelPx(int value) {
    return MulDiv(value, popupWindow ? GetDpiForWindow(popupWindow) : 96, 96);
}
static std::wstring PanelCaption(const TrayItem &item, int cellWidth, bool unique) {
    auto label = FriendlyIconName(item);
    auto fits = [&](const std::wstring &text) {
        return ListView_GetStringWidth(popupList, text.c_str()) <= cellWidth - PanelPx(6);
    };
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
    for (auto space = label.rfind(L' '); unique && space != std::wstring::npos && space > 0;
         space = label.rfind(L' ', space - 1)) {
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
static void ResolveDisplayImage(TrayItem &item) {
    if (item.fallbackImage && !item.path.empty()) {
        HICON extracted = nullptr;
        if (ExtractIconExW(item.path.c_str(), 0, nullptr, &extracted, 1) && extracted) {
            item.image = extracted;
            item.fallbackImage = false;
        }
    }
}
static RECT CursorWorkArea() {
    POINT point;
    GetCursorPos(&point);
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor);
    return monitor.rcWork;
}
static RECT TileRect(int index) {
    RECT rect = {};
    if (popupList && ListView_GetItemRect(popupList, index, &rect, LVIR_BOUNDS))
        MapWindowPoints(popupList, popupWindow, (POINT *)&rect, 2);
    return rect;
}
static void PerformTile(int tile, int action, bool keyboard = false) {
    if (tile < 0 || tile >= (int)popupIcons.size())
        return;
    TrayItem item = std::move(popupIcons[tile]);
    POINT point;
    if (keyboard) {
        RECT rect = TileRect(tile);
        point = {(rect.left + rect.right) / 2, rect.bottom};
        ClientToScreen(popupWindow, &point);
    } else
        GetCursorPos(&point);
    ClosePopup();
    if (Forward(item, action, point) && settingsConfig.foldIcons && mainWindow) {
        reFoldAttempts = 6;
        SetTimer(mainWindow, ReFoldTimer, 250, nullptr);
    }
}
static LRESULT CALLBACK PanelControlProc(HWND control, UINT message, WPARAM w, LPARAM l,
                                         UINT_PTR id, DWORD_PTR) {
    if (message == WM_KEYDOWN) {
        if (w == VK_ESCAPE) {
            ClosePopup();
            return 0;
        }
        if (w == VK_TAB) {
            HWND next = GetNextDlgTabItem(popupWindow, control, GetKeyState(VK_SHIFT) < 0);
            if (next)
                SetFocus(next);
            return 0;
        }
        if (control == popupList &&
            (w == VK_RETURN || w == VK_APPS || (w == VK_F10 && GetKeyState(VK_SHIFT) < 0))) {
            PerformTile(ListView_GetNextItem(popupList, -1, LVNI_FOCUSED), w == VK_RETURN ? 0 : 2,
                        true);
            return 0;
        }
        // 键盘移动、滚动后不能再触发旧位置待定的单击。
        if (control == popupList) {
            KillTimer(popupWindow, SingleTimer);
            pendingClick = -1;
        }
    }
    if (control == popupList && (message == WM_MOUSEWHEEL || message == WM_VSCROLL)) {
        KillTimer(popupWindow, SingleTimer);
        pendingClick = -1;
    }
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(control, PanelControlProc, id);
    return DefSubclassProc(control, message, w, l);
}
static LRESULT CALLBACK PopupProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_ERASEBKGND) {
        RECT client;
        GetClientRect(window, &client);
        FillRect((HDC)w, &client, GetSysColorBrush(COLOR_WINDOW));
        if (popupOptions.showCapture) {
            client.top = client.bottom - PanelPx(PanelFooterHeight);
            FillRect((HDC)w, &client, GetSysColorBrush(COLOR_BTNFACE));
        }
        return 1;
    }
    if (message == WM_NOTIFY && ((NMHDR *)l)->hwndFrom == popupList) {
        auto *header = (NMHDR *)l;
        if (header->code == NM_CUSTOMDRAW && useGroupAccent) {
            auto &custom = *(NMLVCUSTOMDRAW *)l;
            auto &draw = custom.nmcd;
            if (draw.dwDrawStage == CDDS_PREPAINT)
                return CDRF_NOTIFYPOSTPAINT;
            if (draw.dwDrawStage != CDDS_POSTPAINT)
                return CDRF_DODEFAULT;
            for (int group = 0; group < (int)popupGroups.size(); ++group) {
                RECT title = {};
                if (!ListView_GetGroupRect(popupList, group, LVGGR_HEADER, &title) ||
                    !RectVisible(draw.hdc, &title))
                    continue;
                int saved = SaveDC(draw.hdc);
                FillRect(draw.hdc, &title, GetSysColorBrush(COLOR_WINDOW));
                int mid = (title.top + title.bottom) / 2;
                UiStyle::Fill(draw.hdc,
                              {title.left + PanelPx(2), mid - PanelPx(6), title.left + PanelPx(5),
                               mid + PanelPx(6)},
                              UiStyle::Teal);
                title.left += PanelPx(12);
                SelectObject(draw.hdc, popupFont);
                SetTextColor(draw.hdc, GetSysColor(COLOR_WINDOWTEXT));
                SetBkMode(draw.hdc, TRANSPARENT);
                DrawTextW(draw.hdc, popupGroups[group].c_str(), -1, &title,
                          DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
                RestoreDC(draw.hdc, saved);
            }
            return CDRF_DODEFAULT;
        }
        if (header->code == LVN_GETEMPTYMARKUP) {
            auto *empty = (NMLVEMPTYMARKUP *)l;
            empty->dwFlags = EMF_CENTERED;
            wcscpy_s(empty->szMarkup, settingsConfig.foldIcons
                                          ? L"暂无已隐藏的分组图标。右键 T 打开设置。"
                                          : L"折叠已暂停，图标由 Windows 显示。");
            return TRUE;
        }
        if (header->code == LVN_GETINFOTIPW) {
            auto *tip = (NMLVGETINFOTIPW *)l;
            if (tip->iItem >= 0 && tip->iItem < (int)popupIcons.size())
                wcsncpy_s(tip->pszText, tip->cchTextMax,
                          (popupIcons[tip->iItem].tip.empty() ? popupIcons[tip->iItem].process
                                                              : popupIcons[tip->iItem].tip)
                              .c_str(),
                          _TRUNCATE);
            return 0;
        }
        if (header->code == NM_CLICK || header->code == NM_DBLCLK || header->code == NM_RCLICK) {
            auto *click = (NMITEMACTIVATE *)l;
            KillTimer(window, SingleTimer);
            pendingClick = -1;
            if (header->code == NM_CLICK && click->iItem >= 0) {
                pendingClick = click->iItem;
                SetTimer(window, SingleTimer, GetDoubleClickTime(), nullptr);
            } else if (header->code != NM_CLICK)
                PerformTile(click->iItem, header->code == NM_DBLCLK ? 1 : 2);
            return 0;
        }
    }
    if (message == WM_TIMER) {
        if (w == SingleTimer) {
            KillTimer(window, SingleTimer);
            int tile = pendingClick;
            pendingClick = -1;
            PerformTile(tile, 0);
        } else if (w == PopupStatusTimer)
            SetDlgItemTextW(window, CaptureStatusControl, CaptureTimer::StatusText(true).c_str());
        return 0;
    }
    if (message == WM_COMMAND) {
        UINT command = LOWORD(w);
        if (command == CaptureTimer::CaptureNowCommand ||
            command == CaptureTimer::SettingsCommand || command == IDC_RESTORE_ALL) {
            ClosePopup();
            PostMessageW(mainWindow, WM_COMMAND, command, 0);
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
        if (popupImages) {
            ListView_SetImageList(popupList, nullptr, LVSIL_NORMAL);
            ImageList_Destroy(popupImages);
            popupImages = nullptr;
        }
        popupIcons.clear();
        popupList = nullptr;
        popupWindow = nullptr;
        pendingClick = -1;
        return 0;
    }
    if (message == WM_NCDESTROY && popupFont) {
        DeleteObject(popupFont);
        popupFont = nullptr;
    }
    return DefWindowProcW(window, message, w, l);
}
static void OpenTrayPanel() {
    ClosePopup();
    popupOptions = settingsConfig.panel;
    popupGroups.clear();
    auto model = TrayPanel::Build(items, settingsConfig);
    for (const auto &group : model.groups)
        popupGroups.push_back(group.name);
    std::map<std::wstring, int> perPath;
    std::wstring trace;
    for (size_t n = 0; n < items.size(); ++n) {
        auto &item = items[n];
        ++perPath[item.path];
        const auto &row = model.rows[n];
        if (!row.Shown())
            item.image.Reset();
        if (DebugLog::enabled &&
            (row.Shown() || item.pending || !item.group.empty() || (item.state & TBSTATE_HIDDEN))) {
            trace += L"\r\n  " + item.process + L" id=" + Number(item.id) +
                     (row.Shown() ? L" show=" : L" skip=") + TrayPanel::Reason(row.status);
        }
    }
    RECT work = CursorWorkArea();
    popupWindow =
        CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, PopupClass, L"托盘分组",
                        WS_POPUP | WS_BORDER | WS_CLIPCHILDREN, work.left + 8, work.top + 8, 420,
                        100, mainWindow, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!popupWindow) {
        LogError(L"无法打开分组面板");
        return;
    }
    // T 面板可能在与主窗口不同的屏幕上弹出，按所在屏幕获取系统字体。
    NONCLIENTMETRICSW metrics = {};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0,
                                   GetDpiForWindow(popupWindow)))
        popupFont = CreateFontIndirectW(&metrics.lfMessageFont);
    HIGHCONTRASTW contrast = {sizeof(contrast)};
    useGroupAccent = popupFont &&
                     SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                     !(contrast.dwFlags & HCF_HIGHCONTRASTON);
    int width = std::min(PanelPx(popupOptions.width), (int)(work.right - work.left - PanelPx(12)));
    int gap = PanelPx(12), footer = popupOptions.showCapture ? PanelPx(PanelFooterHeight) : gap;
    int rows = 0;
    for (const auto &group : model.groups)
        rows += ((int)group.indices.size() + popupOptions.columns - 1) / popupOptions.columns;
    int rowHeight = PanelPx(popupOptions.iconSize + (popupOptions.showNames ? 36 : 25));
    int desired = rows * rowHeight + (int)popupGroups.size() * PanelPx(42);
    int height = std::min(std::max(PanelPx(130), desired) + footer + gap,
                          (int)(work.bottom - work.top - PanelPx(12)));
    POINT position;
    GetCursorPos(&position);
    RECT bounds = {0, 0, width, height};
    AdjustWindowRectExForDpi(&bounds, WS_POPUP | WS_BORDER, FALSE, WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                             GetDpiForWindow(popupWindow));
    int outerWidth = bounds.right - bounds.left, outerHeight = bounds.bottom - bounds.top;
    position.x =
        std::clamp((int)position.x - outerWidth / 2, (int)work.left, (int)work.right - outerWidth);
    position.y =
        std::clamp((int)position.y - outerHeight, (int)work.top, (int)work.bottom - outerHeight);
    SetWindowPos(popupWindow, HWND_TOPMOST, position.x, position.y, outerWidth, outerHeight, 0);
    popupList = CreateWindowExW(
        0, WC_LISTVIEWW, L"分组图标",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_ICON | LVS_SINGLESEL | LVS_AUTOARRANGE |
            LVS_NOLABELWRAP | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
        gap, gap, width - gap * 2, height - footer - gap, popupWindow,
        (HMENU)(INT_PTR)IDC_PANEL_ICONS, GetModuleHandleW(nullptr), nullptr);
    if (!popupList) {
        ClosePopup();
        return;
    }
    ListView_SetExtendedListViewStyle(popupList, LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    SetWindowTheme(popupList, L"Explorer", nullptr);
    auto font = (WPARAM)(popupFont ? popupFont : appFont);
    SendMessageW(popupList, WM_SETFONT, font, FALSE);
    int size = PanelPx(popupOptions.iconSize);
    UiStyle::IconPainter painter(size, size);
    popupImages = ImageList_Create(size, size, ILC_COLOR24, (int)model.count, 4);
    ListView_SetImageList(popupList, popupImages, LVSIL_NORMAL);
    int maxHeight = work.bottom - work.top - PanelPx(12);
    // 系统组视图会在首尾留边，同时为滚动条留位，避免最后一列被挤到下一行。
    int scroll = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(popupWindow));
    int cellWidth = (width - gap * 2 - scroll - PanelPx(4)) / popupOptions.columns;
    ListView_SetIconSpacing(popupList, cellWidth, rowHeight);
    ListView_EnableGroupView(popupList, TRUE);
    popupIcons.reserve(model.count);
    for (size_t n = 0; n < popupGroups.size(); ++n) {
        LVGROUP group = {};
        group.cbSize = sizeof(group);
        group.mask = LVGF_HEADER | LVGF_GROUPID;
        group.iGroupId = (int)n;
        group.pszHeader = (LPWSTR)popupGroups[n].c_str();
        ListView_InsertGroup(popupList, -1, &group);
        for (size_t source : model.groups[n].indices) {
            auto &icon = items[source];
            auto label = popupOptions.showNames
                             ? PanelCaption(icon, cellWidth, perPath[icon.path] == 1)
                             : L"";
            LVITEMW item = {};
            item.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_GROUPID;
            item.iItem = (int)popupIcons.size();
            item.pszText = label.data();
            ResolveDisplayImage(icon);
            int index = painter.Add(popupImages, icon.image, GetSysColor(COLOR_WINDOW));
            item.iImage = index >= 0 ? index : I_IMAGENONE;
            item.iGroupId = group.iGroupId;
            // 图像列表已复制像素，立即释放扫描得到的 HICON。
            icon.image.Reset();
            if (ListView_InsertItem(popupList, &item) >= 0) {
                popupIcons.push_back(icon);
                if (model.rows[source].status == TrayPanel::Status::Candidate)
                    TrayPanel::ApplyHint(popupIcons.back(), settingsConfig);
            }
        }
    }
    // 使用系统实际排版尺寸收紧面板，不用手工估算字体和组标题高度。
    int content = PanelPx(40);
    for (int n = 0; n < (int)popupIcons.size(); ++n) {
        RECT tile = {};
        if (ListView_GetItemRect(popupList, n, &tile, LVIR_BOUNDS))
            content = std::max(content, (int)tile.bottom);
    }
    for (int n = 0; n < (int)popupGroups.size(); ++n) {
        RECT header = {};
        if (ListView_GetGroupRect(popupList, n, LVGGR_GROUP, &header))
            content = std::max(content, (int)header.bottom);
    }
    height = std::min(maxHeight, std::max(PanelPx(76), content + PanelPx(3)) + footer + gap);
    bounds = {0, 0, width, height};
    AdjustWindowRectExForDpi(&bounds, WS_POPUP | WS_BORDER, FALSE, WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                             GetDpiForWindow(popupWindow));
    outerHeight = bounds.bottom - bounds.top;
    GetCursorPos(&position);
    position.x =
        std::clamp((int)position.x - outerWidth / 2, (int)work.left, (int)work.right - outerWidth);
    position.y =
        std::clamp((int)position.y - outerHeight, (int)work.top, (int)work.bottom - outerHeight);
    SetWindowPos(popupWindow, HWND_TOPMOST, position.x, position.y, outerWidth, outerHeight, 0);
    SetWindowPos(popupList, nullptr, gap, gap, width - gap * 2, height - footer - gap,
                 SWP_NOZORDER);
    const int corner = PanelPx(32);
    HRGN region = CreateRoundRectRgn(0, 0, outerWidth + 1, outerHeight + 1, corner, corner);
    if (region && !SetWindowRgn(popupWindow, region, FALSE))
        DeleteObject(region);
    if (popupOptions.showCapture) {
        int top = height - footer + PanelPx(8), space = PanelPx(6);
        int buttonWidth = std::min(PanelPx(76), (width - gap * 2 - PanelPx(102)) / 3 - space);
        int firstButton = width - gap - 3 * buttonWidth - 2 * space;
        HWND status = CreateWindowExW(0, L"STATIC", CaptureTimer::StatusText(true).c_str(),
                                      WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, gap, top,
                                      firstButton - gap - space, PanelPx(38), popupWindow,
                                      (HMENU)(INT_PTR)CaptureStatusControl,
                                      GetModuleHandleW(nullptr), nullptr);
        SendMessageW(status, WM_SETFONT, font, FALSE);
        const wchar_t *labels[] = {L"立即截图", L"截图设置", L"恢复全部"};
        const UINT commands[] = {CaptureTimer::CaptureNowCommand, CaptureTimer::SettingsCommand,
                                 IDC_RESTORE_ALL};
        for (int n = 0; n < 3; ++n) {
            HWND button = CreateWindowExW(
                0, L"BUTTON", labels[n], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                firstButton + n * (buttonWidth + space), top + PanelPx(4), buttonWidth, PanelPx(26),
                popupWindow, (HMENU)(INT_PTR)commands[n], GetModuleHandleW(nullptr), nullptr);
            SendMessageW(button, WM_SETFONT, font, FALSE);
            SetWindowSubclass(button, PanelControlProc, 1, 0);
        }
        SetTimer(popupWindow, PopupStatusTimer, 1000, nullptr);
    }
    SetWindowSubclass(popupList, PanelControlProc, 1, 0);
    ShowWindow(popupWindow, SW_SHOWNORMAL);
    SetForegroundWindow(popupWindow);
    SetFocus(popupList);
    DebugLog::Write(L"POPUP native list groups=" + Number(popupGroups.size()) + L" icons=" +
                    Number(popupIcons.size()) + trace);
}
static void ShowGroups() {
    ClosePopup();
    Refresh(false, true);
    OpenTrayPanel();
}
