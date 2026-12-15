#pragma once
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include "TraySettingsIds.h"
#include "../common/NativeHandles.h"

// 保留系统控件的键盘、辅助功能和通知行为，只接管视觉样式。
namespace UiStyle {
inline constexpr COLORREF Ink = RGB(28, 44, 57), Muted = RGB(83, 102, 118),
                          Teal = RGB(49, 161, 139), Accent = RGB(17, 118, 102),
                          Line = RGB(215, 225, 230), White = RGB(255, 255, 255),
                          Subtle = RGB(244, 248, 249);
inline int Scale(HWND window, int value) {
    return MulDiv(value, GetDpiForWindow(window), 96);
}
inline void FitClient(HWND window, int width, int height) {
    RECT rect = {0, 0, Scale(window, width), Scale(window, height)};
    AdjustWindowRectExForDpi(&rect, GetWindowLongW(window, GWL_STYLE), FALSE,
                             GetWindowLongW(window, GWL_EXSTYLE), GetDpiForWindow(window));
    SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOMOVE | SWP_NOZORDER);
}
inline constexpr UINT_PTR WindowSubclass = 0x54475549;
struct WindowState {
    HFONT font = nullptr, title = nullptr, caption = nullptr;
    ~WindowState() {
        if (font)
            DeleteObject(font);
        if (title)
            DeleteObject(title);
        if (caption)
            DeleteObject(caption);
    }
};
inline void Fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
}
// 同一列表复用一个绘图面。系统托盘有纯白图标，在白底上需要深色衬底。
class IconPainter {
    int cell, size;
    NativeHandles::ScreenDC screen;
    NativeHandles::MemoryDC dc{screen};
    void *pixels = nullptr;
    NativeHandles::GdiObject bitmap;
    HBITMAP CreateSurface() {
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = cell;
        info.bmiHeader.biHeight = -cell;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        return CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    }
    bool NeedsContrast() const {
        GdiFlush();
        const auto *data = static_cast<const RGBQUAD *>(pixels);
        for (int i = 0; i < cell * cell; ++i)
            if (data[i].rgbRed < 185 || data[i].rgbGreen < 185 || data[i].rgbBlue < 185)
                return false;
        return true;
    }

  public:
    IconPainter(int cell, int size) : cell(cell), size(size), bitmap(CreateSurface()) {}
    int Add(HIMAGELIST images, HICON icon, COLORREF background = White) {
        if (!images || !icon)
            return -1;
        {
            NativeHandles::Selection selected(dc, bitmap);
            if (!pixels || !selected.Valid())
                return ImageList_AddIcon(images, icon);
            Fill(dc, {0, 0, cell, cell}, background);
            int inset = (cell - size) / 2;
            if (!DrawIconEx(dc, inset, inset, icon, size, size, 0, nullptr, DI_NORMAL))
                return ImageList_AddIcon(images, icon);
            if (NeedsContrast()) {
                int margin = inset > 2 ? inset / 2 : 0;
                int padding = margin ? inset : cell / 8;
                Fill(dc, {0, 0, cell, cell}, background);
                int saved = SaveDC(dc);
                SelectObject(dc, GetStockObject(DC_BRUSH));
                SelectObject(dc, GetStockObject(NULL_PEN));
                SetDCBrushColor(dc, Muted);
                RoundRect(dc, margin, margin, cell - margin + 1, cell - margin + 1, cell / 2,
                          cell / 2);
                RestoreDC(dc, saved);
                int inner = cell - 2 * padding;
                DrawIconEx(dc, padding, padding, icon, inner, inner, 0, nullptr, DI_NORMAL);
            }
            // GDI 填充背景会清空 alpha，32 位图标却会写入 alpha。交给图像列表前
            // 统一为不透明的合成结果，否则只留下图案，衬底会再次变透明。
            GdiFlush();
            auto *data = static_cast<RGBQUAD *>(pixels);
            for (int i = 0; i < cell * cell; ++i)
                data[i].rgbReserved = 255;
        }
        return ImageList_Add(images, (HBITMAP)(HGDIOBJ)bitmap, nullptr);
    }
};
inline void DrawButton(const NMCUSTOMDRAW &draw) {
    HWND button = draw.hdr.hwndFrom;
    const int command = GetDlgCtrlID(button);
    const bool primary = command == IDOK || command == IDC_CAPTURE_NOW ||
                         (GetWindowLongW(GetParent(button), GWL_STYLE) & WS_POPUP &&
                          (GetWindowLongW(button, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON);
    const bool enabled = IsWindowEnabled(button);
    const bool pressed = draw.uItemState & CDIS_SELECTED;
    const bool hover = draw.uItemState & CDIS_HOT;
    COLORREF surface = pressed ? RGB(219, 238, 235) : hover ? RGB(233, 247, 244) : White;
    if (primary)
        surface = pressed ? RGB(12, 88, 76) : hover ? RGB(20, 137, 117) : Accent;
    if (!enabled)
        surface = Subtle;
    HDC dc = draw.hdc;
    int saved = SaveDC(dc);
    RECT rect = draw.rc;
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, surface);
    SetDCPenColor(dc, enabled && (primary || hover) ? Accent : Line);
    int radius = Scale(button, 10);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius, radius);
    wchar_t caption[128] = {};
    GetWindowTextW(button, caption, 128);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, !enabled ? RGB(135, 149, 158) : primary ? White : Ink);
    SelectObject(dc, (HFONT)SendMessageW(button, WM_GETFONT, 0, 0));
    DrawTextW(dc, caption, -1, &rect, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_HIDEPREFIX);
    if (GetFocus() == button && !(SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        InflateRect(&rect, -3, -3);
        DrawFocusRect(dc, &rect);
    }
    RestoreDC(dc, saved);
}
inline LRESULT CALLBACK ListProc(HWND list, UINT message, WPARAM w, LPARAM l, UINT_PTR id,
                                 DWORD_PTR) {
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(list, ListProc, id);
    if (message == WM_NOTIFY && l && ((NMHDR *)l)->code == NM_CUSTOMDRAW &&
        ((NMHDR *)l)->hwndFrom == ListView_GetHeader(list)) {
        auto &draw = *(NMCUSTOMDRAW *)l;
        if (draw.dwDrawStage == CDDS_PREPAINT)
            return CDRF_NOTIFYITEMDRAW;
        if (draw.dwDrawStage == CDDS_ITEMPREPAINT) {
            wchar_t label[64] = {};
            HDITEMW column = {};
            column.mask = HDI_TEXT;
            column.pszText = label;
            column.cchTextMax = ARRAYSIZE(label);
            Header_GetItem(draw.hdr.hwndFrom, (int)draw.dwItemSpec, &column);
            RECT rect = draw.rc;
            Fill(draw.hdc, rect, RGB(236, 244, 243));
            rect.left += Scale(list, 7);
            SetBkMode(draw.hdc, TRANSPARENT);
            SetTextColor(draw.hdc, RGB(48, 77, 81));
            DrawTextW(draw.hdc, label, -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            return CDRF_SKIPDEFAULT;
        }
    }
    return DefSubclassProc(list, message, w, l);
}
inline LRESULT CALLBACK TabProc(HWND tab, UINT message, WPARAM w, LPARAM l, UINT_PTR id,
                                DWORD_PTR) {
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(tab, TabProc, id);
    if (message != WM_PAINT && message != WM_PRINTCLIENT)
        return DefSubclassProc(tab, message, w, l);
    PAINTSTRUCT paint = {};
    HDC dc = message == WM_PAINT ? BeginPaint(tab, &paint) : (HDC)w;
    int saved = SaveDC(dc);
    RECT client;
    GetClientRect(tab, &client);
    Fill(dc, client, White);
    SelectObject(dc, (HFONT)SendMessageW(tab, WM_GETFONT, 0, 0));
    SetBkMode(dc, TRANSPARENT);
    int active = TabCtrl_GetCurSel(tab);
    for (int i = 0; i < TabCtrl_GetItemCount(tab); ++i) {
        RECT rect = {};
        TabCtrl_GetItemRect(tab, i, &rect);
        wchar_t text[64] = {};
        TCITEMW item = {};
        item.mask = TCIF_TEXT;
        item.pszText = text;
        item.cchTextMax = ARRAYSIZE(text);
        TabCtrl_GetItem(tab, i, &item);
        SetTextColor(dc, i == active ? Accent : Muted);
        DrawTextW(dc, text, -1, &rect, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        if (i == active) {
            int inset = Scale(tab, 14);
            Fill(dc,
                 {rect.left + inset, rect.bottom - Scale(tab, 3), rect.right - inset, rect.bottom},
                 Accent);
            if (GetFocus() == tab && !(SendMessageW(tab, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
                DrawFocusRect(dc, &rect);
        }
    }
    RestoreDC(dc, saved);
    if (message == WM_PAINT)
        EndPaint(tab, &paint);
    return 0;
}
inline LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id,
                                   DWORD_PTR data) {
    if (message == WM_ERASEBKGND) {
        RECT client;
        GetClientRect(window, &client);
        Fill((HDC)w, client, White);
        return TRUE;
    }
    if (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORDLG || message == WM_CTLCOLORBTN) {
        int control = GetDlgCtrlID((HWND)l);
        bool muted = control == IDC_UI_SUBTITLE || control == IDC_UI_FOOTNOTE;
        SetTextColor((HDC)w, muted ? Muted : Ink);
        SetBkColor((HDC)w, White);
        return (LRESULT)GetStockObject(WHITE_BRUSH);
    }
    if (message == WM_NOTIFY && l && ((NMHDR *)l)->code == NM_CUSTOMDRAW) {
        auto &draw = *(NMCUSTOMDRAW *)l;
        HWND child = draw.hdr.hwndFrom;
        wchar_t cls[32] = {};
        GetClassNameW(child, cls, ARRAYSIZE(cls));
        if (!wcscmp(cls, L"Button") && draw.dwDrawStage == CDDS_PREPAINT &&
            (GetWindowLongW(child, GWL_STYLE) & BS_TYPEMASK) <= BS_DEFPUSHBUTTON) {
            DrawButton(draw);
            return CDRF_SKIPDEFAULT;
        }
        if (draw.hdr.idFrom == IDC_ICON_LIST && !wcscmp(cls, WC_LISTVIEWW)) {
            auto &row = *(NMLVCUSTOMDRAW *)l;
            switch (draw.dwDrawStage) {
            case CDDS_PREPAINT:
                return CDRF_NOTIFYITEMDRAW;
            case CDDS_ITEMPREPAINT:
                return CDRF_NOTIFYSUBITEMDRAW;
            case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
                row.clrTextBk = draw.dwItemSpec % 2 ? Subtle : White;
                row.clrText = row.iSubItem == 2 ? Muted : Ink;
                if (row.iSubItem == 2) {
                    wchar_t value[32] = {};
                    ListView_GetItemText(child, (int)draw.dwItemSpec, 2, value, ARRAYSIZE(value));
                    if (!wcscmp(value, L"已折叠") || !wcscmp(value, L"仅在面板"))
                        row.clrText = Accent;
                    else if (!wcscmp(value, L"待确认") || !wcscmp(value, L"仍在托盘") ||
                             !wcscmp(value, L"面板候选") || !wcscmp(value, L"无可用回调"))
                        row.clrText = RGB(158, 85, 13);
                }
                return CDRF_NEWFONT;
            }
            }
        }
    }
    if (message == WM_NCDESTROY) {
        auto *state = reinterpret_cast<WindowState *>(data);
        RemoveWindowSubclass(window, WindowProc, id);
        auto result = DefSubclassProc(window, message, w, l);
        delete state;
        return result;
    }
    return DefSubclassProc(window, message, w, l);
}
inline void StyleChildren(HWND window) {
    DWORD_PTR data = 0;
    if (!GetWindowSubclass(window, WindowProc, WindowSubclass, &data))
        return;
    auto &style = *reinterpret_cast<WindowState *>(data);
    for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        int id = GetDlgCtrlID(child);
        auto font = (id == IDC_UI_TITLE || id == IDC_ABOUT_VERSION) ? style.title : style.font;
        if (id == IDC_PANEL_ICONS || (id == IDC_UI_SUBTITLE && GetDlgItem(window, IDC_PANEL_ICONS)))
            font = style.caption;
        if (font)
            SendMessageW(child, WM_SETFONT, (WPARAM)font, TRUE);
        wchar_t cls[64] = {};
        GetClassNameW(child, cls, 64);
        if (!wcscmp(cls, WC_LISTVIEWW)) {
            SetWindowTheme(child, L"Explorer", nullptr);
            if (id == IDC_ICON_LIST || id == IDC_RULE_LIST)
                SetWindowSubclass(child, ListProc, WindowSubclass, 0);
        }
        if (!wcscmp(cls, WC_TABCONTROLW) &&
            !GetWindowSubclass(child, TabProc, WindowSubclass, &data)) {
            SetWindowLongW(child, GWL_STYLE,
                           GetWindowLongW(child, GWL_STYLE) | TCS_FIXEDWIDTH | WS_CLIPSIBLINGS);
            TabCtrl_SetItemSize(child, Scale(window, 82), Scale(window, 30));
            SetWindowSubclass(child, TabProc, WindowSubclass, 0);
        }
    }
}
inline void Attach(HWND window) {
    DWORD_PTR previous = 0;
    if (!window || GetWindowSubclass(window, WindowProc, WindowSubclass, &previous))
        return;
    HIGHCONTRASTW contrast = {sizeof(contrast)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON))
        return;
    auto *state = new WindowState;
    LOGFONTW font = {};
    wcscpy_s(font.lfFaceName, L"Microsoft YaHei UI");
    font.lfHeight = -Scale(window, 14);
    font.lfWeight = FW_NORMAL;
    font.lfQuality = CLEARTYPE_QUALITY;
    font.lfCharSet = DEFAULT_CHARSET;
    state->font = CreateFontIndirectW(&font);
    font.lfHeight = -Scale(window, 12);
    state->caption = CreateFontIndirectW(&font);
    font.lfHeight = -Scale(window, 20);
    font.lfWeight = FW_BOLD;
    state->title = CreateFontIndirectW(&font);
    if (!SetWindowSubclass(window, WindowProc, WindowSubclass, (DWORD_PTR)state)) {
        delete state;
        return;
    }
    HWND owner = GetWindow(window, GW_OWNER);
    if (owner)
        for (int size : {ICON_BIG, ICON_SMALL}) {
            auto icon = SendMessageW(owner, WM_GETICON, size, 0);
            if (icon)
                SendMessageW(window, WM_SETICON, size, icon);
        }
    StyleChildren(window);
}
} // namespace UiStyle
