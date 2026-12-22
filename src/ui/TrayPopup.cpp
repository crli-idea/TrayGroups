#include "TrayPopup.h"
#include "../common/TraySupport.h"
#include "TrayList.h"

static constexpr UINT                            PopupStatusTimer = 2201;
static constexpr std::pair<UINT, const wchar_t*> PanelButtons[]   = {{IDC_CAPTURE_NOW, L"立即截图"},
                                                                     {IDC_CAPTURE_SETTINGS, L"截图设置"},
                                                                     {IDC_RESTORE_ALL, L"恢复全部"}};
std::wstring                                     PanelWindow::Caption(const TrayItem& item, int cellWidth, bool unique) const {
    auto label = TrayPanel::FriendlyIconName(item);
    auto fits  = [&](const std::wstring& text) { return ListView_GetStringWidth(list, text.c_str()) <= cellWidth; };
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
    return TraySupport::Trim(label.substr(0, lo)) + L"…";
}
POINT PanelAnchor() {
    POINT point = {};
    GetCursorPos(&point);
    return point;
}
RECT PanelWorkArea(POINT point) {
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor);
    return monitor.rcWork;
}
RECT PanelWindow::TileRect(int index) const {
    RECT rect = {};
    if (list && ListView_GetItemRect(list, index, &rect, LVIR_BOUNDS))
        MapWindowPoints(list, window, (POINT*)&rect, 2);
    return rect;
}
void PanelWindow::PerformTile(int tile, int action, bool keyboard) {
    if ((size_t)tile >= icons.size())
        return;
    TrayItem item  = std::move(icons[tile]);
    POINT    point = PanelAnchor();
    if (keyboard) {
        RECT rect = TileRect(tile);
        point     = {(rect.left + rect.right) / 2, rect.bottom};
        ClientToScreen(window, &point);
    }
    auto send = std::move(activate);
    Close();
    send(item, action, point);
}
static LRESULT CALLBACK PanelControlProc(HWND control, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    auto& panel = *(PanelWindow*)data;
    if (message == WM_KEYDOWN) {
        if (w == VK_ESCAPE)
            return SendMessageW(panel.window, WM_CLOSE, 0, 0);
        if (w == VK_TAB) {
            HWND next = GetNextDlgTabItem(panel.window, control, GetKeyState(VK_SHIFT) < 0);
            if (next)
                SetFocus(next);
            return 0;
        }
        if (control == panel.list && (w == VK_RETURN || w == VK_APPS || (w == VK_F10 && GetKeyState(VK_SHIFT) < 0))) {
            panel.PerformTile(ListView_GetNextItem(panel.list, -1, LVNI_FOCUSED), w == VK_RETURN ? 0 : 2, true);
            return 0;
        }
        // 键盘移动、滚动后不能再触发旧位置待定的单击。
        if (control == panel.list) {
            panel.CancelClick();
            if (w == VK_END || w == VK_HOME) {
                // 带边框的组视图只保证文字可见，选中框可能仍压在边框下。
                // 先让列表完成键盘选择，再将首尾行完整滚进客户区。
                auto result = DefSubclassProc(control, message, w, l);
                SendMessageW(control, WM_VSCROLL, w == VK_END ? SB_BOTTOM : SB_TOP, 0);
                return result;
            }
        }
    }
    if (control == panel.list && (message == WM_MOUSEWHEEL || message == WM_VSCROLL))
        panel.CancelClick();
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(control, PanelControlProc, id);
    return DefSubclassProc(control, message, w, l);
}
LRESULT CALLBACK PopupProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* view = (PanelWindow*)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (!view)
        return DefWindowProcW(window, message, w, l);
    auto& panel = *view;
    switch (message) {
    case WM_NOTIFY: {
        auto& header = *(NMHDR*)l;
        if (header.hwndFrom != panel.list)
            break;
        switch (header.code) {
        case LVN_GETEMPTYMARKUP: {
            auto* empty    = (NMLVEMPTYMARKUP*)l;
            empty->dwFlags = EMF_CENTERED;
            wcscpy_s(empty->szMarkup, panel.folding ? L"暂无已隐藏的分组图标。右键 T 打开设置。" : L"折叠已暂停，图标由 Windows 显示。");
            return TRUE;
        }
        case LVN_GETINFOTIPW:
            UiStyle::SetIconTip(l, panel.icons, false);
            return 0;
        case NM_CLICK:
        case NM_DBLCLK:
        case NM_RCLICK: {
            panel.CancelClick();
            int row = ((NMITEMACTIVATE*)l)->iItem;
            if (row < 0)
                return 0;
            if (header.code == NM_CLICK) {
                panel.pending = row;
                SetTimer(window, SingleTimer, GetDoubleClickTime(), nullptr);
            } else
                panel.PerformTile(row, header.code == NM_DBLCLK ? 1 : 2);
            return 0;
        }
        }
        break;
    }
    case WM_TIMER:
        if (w == SingleTimer) {
            panel.PerformTile(panel.CancelClick(), 0);
        } else if (w == PopupStatusTimer)
            SetDlgItemTextW(window, CaptureStatusControl, panel.status(true).c_str());
        return 0;
    case WM_COMMAND:
        if (std::any_of(std::begin(PanelButtons), std::end(PanelButtons), [w](auto button) { return button.first == w; })) {
            PostMessageW(GetWindow(window, GW_OWNER), WM_COMMAND, w, 0);
            panel.Close();
        }
        return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE)
            return SendMessageW(window, WM_CLOSE, 0, 0);
        break;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE)
            PostMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    case WM_DESTROY:
        ListView_SetImageList(panel.list, nullptr, LVSIL_NORMAL);
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        if (window == panel.window)
            panel = {};
        break;
    }
    return DefWindowProcW(window, message, w, l);
}
void PanelWindow::Open(HWND owner, POINT position, const TrayConfig::Panel& popupOptions, TrayPanel::Model data) {
    RECT work = PanelWorkArea(position);
    window    = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, PopupClass, L"托盘分组", WS_POPUP | WS_BORDER | WS_CLIPCHILDREN, work.left + 8,
                                work.top + 8, 420, 100, owner, nullptr, GetModuleHandleW(nullptr), this);
    if (!window)
        return;
    // T 面板可能在与主窗口不同的屏幕上弹出，按所在屏幕获取系统字体。
    const auto dpi = GetDpiForWindow(window);
    const auto px  = [dpi](int value) { return MulDiv(value, dpi, 96); };
    font           = UiStyle::MessageFont(dpi);
    auto textFont  = font ? (HFONT)font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    int  width     = std::min(px(popupOptions.width), (int)(work.right - work.left - px(12)));
    int  gap = px(8), footer = popupOptions.showCapture ? px(48) : gap;
    int  maxHeight = work.bottom - work.top - px(12);
    int  rowHeight = px(popupOptions.iconSize + (popupOptions.showNames ? 31 : 18));
    // 先让系统列表在可用高度内完成排版，再按实际内容一次定位整个窗口。
    list = UiStyle::Child(window, WC_LISTVIEWW, L"分组图标",
                          WS_TABSTOP | WS_BORDER | LVS_ICON | LVS_SINGLESEL | LVS_AUTOARRANGE | LVS_NOLABELWRAP | LVS_SHOWSELALWAYS |
                              LVS_SHAREIMAGELISTS,
                          gap, gap, width - 2 * gap, maxHeight - footer - gap, IDC_PANEL_ICONS, textFont);
    if (!list) {
        Close();
        return;
    }
    ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    SetWindowTheme(list, L"Explorer", nullptr);
    int                  size = px(popupOptions.iconSize);
    UiStyle::IconPainter painter(size, size);
    images = ImageList_Create(size, size, ILC_COLOR24, (int)data.count, 4);
    ListView_SetImageList(list, images, LVSIL_NORMAL);
    RECT listClient = {};
    GetClientRect(list, &listClient);
    int frame = maxHeight - footer - gap - listClient.bottom;
    // 系统组视图在两侧留边，预先留出滚动条宽度，避免缩短窗口时最后一列换行。
    int scroll    = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
    int cellWidth = (listClient.right - scroll - px(4)) / popupOptions.columns;
    ListView_SetIconSpacing(list, cellWidth, rowHeight);
    ListView_EnableGroupView(list, TRUE);
    std::map<std::wstring, int> perPath;
    for (const auto& item : data.icons)
        ++perPath[item.path];
    icons.reserve(data.count);
    size_t source = 0;
    for (size_t n = 0; n < data.groups.size(); ++n) {
        LVGROUP group{sizeof(group)};
        group.mask                  = LVGF_HEADER | LVGF_GROUPID;
        group.iGroupId              = (int)n;
        const auto& [name, entries] = data.groups[n];
        auto title                  = name + L" (" + std::to_wstring(entries) + L")";
        group.pszHeader             = title.data();
        ListView_InsertGroup(list, -1, &group);
        for (size_t i = 0; i < entries; ++i) {
            auto& icon  = data.icons[source++];
            auto  label = popupOptions.showNames ? Caption(icon, cellWidth - px(6), perPath.at(icon.path) == 1) : L"";
            int   index = painter.Add(images, icon);
            if (UiStyle::Insert(list, (int)icons.size(), std::move(label), index >= 0 ? index : I_IMAGENONE, group.iGroupId) >= 0)
                icons.push_back(std::move(icon));
        }
    }
    // 使用系统实际排版尺寸收紧面板，不用手工估算字体和组标题高度。
    int content = px(40);
    for (int n = 0; n < (int)icons.size(); ++n) {
        RECT tile = {};
        if (ListView_GetItemRect(list, n, &tile, LVIR_BOUNDS))
            content = std::max(content, (int)tile.bottom);
    }
    for (int n = 0; n < (int)data.groups.size(); ++n) {
        RECT header = {};
        if (ListView_GetGroupRect(list, n, LVGGR_GROUP, &header))
            content = std::max(content, (int)header.bottom);
    }
    int  height = std::min(maxHeight, std::max(px(66), content + frame + px(3)) + footer + gap);
    RECT bounds = {0, 0, width, height};
    AdjustWindowRectExForDpi(&bounds, WS_POPUP | WS_BORDER, FALSE, WS_EX_TOOLWINDOW | WS_EX_TOPMOST, dpi);
    int  outerWidth = bounds.right - bounds.left, outerHeight = bounds.bottom - bounds.top;
    auto placed = UiStyle::FitToWorkArea(work, position.x - outerWidth / 2, position.y - outerHeight, outerWidth, outerHeight);
    SetWindowPos(window, HWND_TOPMOST, placed.left, placed.top, outerWidth, outerHeight, 0);
    SetWindowPos(list, nullptr, gap, gap, width - gap * 2, height - footer - gap, SWP_NOZORDER);
    if (popupOptions.showCapture) {
        int           top = height - footer + px(6), space = px(6);
        constexpr int count       = std::size(PanelButtons);
        int           buttonWidth = std::min(px(82), (width - gap * 2 - px(102)) / count - space);
        int           firstButton = width - gap - count * buttonWidth - (count - 1) * space;
        UiStyle::Child(window, L"STATIC", status(true).c_str(), SS_LEFT | SS_NOPREFIX, gap, top, firstButton - gap - space, px(38),
                       CaptureStatusControl, textFont);
        for (int n = 0; n < count; ++n) {
            HWND button = UiStyle::Child(window, L"BUTTON", PanelButtons[n].second, WS_TABSTOP | BS_PUSHBUTTON,
                                         firstButton + n * (buttonWidth + space), top + px(4), buttonWidth, px(26), PanelButtons[n].first, textFont);
            SetWindowSubclass(button, PanelControlProc, 1, (DWORD_PTR)this);
        }
        SetTimer(window, PopupStatusTimer, 1000, nullptr);
    }
    SetWindowSubclass(list, PanelControlProc, 1, (DWORD_PTR)this);
    ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
    SetFocus(list);
}
