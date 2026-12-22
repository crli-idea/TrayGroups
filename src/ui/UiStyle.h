#pragma once
#include <windows.h>

#include "../common/NativeHandles.h"
#include "TraySettingsIds.h"
#include <commctrl.h>
#include <initializer_list>
#include <uxtheme.h>
// 对话框使用系统主题。只为图标和 T 面板提供绘图辅助。
namespace UiStyle {
inline constexpr COLORREF Muted = RGB(83, 102, 118), White = RGB(255, 255, 255);
inline int                Scale(HWND window, int value) {
    return MulDiv(value, GetDpiForWindow(window), 96);
}
inline HFONT MessageFont(UINT dpi, int size = 0) {
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    auto&             font = metrics.lfMessageFont;
    if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi)) {
        font.lfHeight = -14;
        wcscpy_s(font.lfFaceName, L"Microsoft YaHei UI");
    }
    if (size)
        font.lfHeight = -MulDiv(size, dpi, 96);
    return CreateFontIndirectW(&font);
}
inline void Register(const wchar_t* name, WNDPROC proc, HICON icon = nullptr, UINT style = 0, int background = COLOR_WINDOW) {
    WNDCLASSW cls{style, proc, 0, 0, GetModuleHandleW(nullptr), icon, LoadCursorW(nullptr, IDC_ARROW), GetSysColorBrush(background), nullptr, name};
    RegisterClassW(&cls);
}
inline HWND Child(HWND parent, const wchar_t* type, const wchar_t* label, DWORD style, int x, int y, int width, int height, int id, HFONT font) {
    auto child = CreateWindowExW(0, type, label, WS_CHILD | WS_VISIBLE | style, x, y, width, height, parent, (HMENU)(INT_PTR)id,
                                 GetModuleHandleW(nullptr), nullptr);
    if (child)
        SendMessageW(child, WM_SETFONT, (WPARAM)font, FALSE);
    return child;
}
inline int Insert(HWND list, int n, std::wstring label, int image = I_IMAGENONE, int group = -1) {
    LVITEMW row{LVIF_TEXT, n};
    row.pszText = label.data();
    if (image != I_IMAGENONE)
        row.mask |= LVIF_IMAGE;
    if (group >= 0)
        row.mask |= LVIF_GROUPID;
    row.iImage   = image;
    row.iGroupId = group;
    return ListView_InsertItem(list, &row);
}
struct Column {
    const wchar_t* title;
    int            percent;
};
inline void InitColumns(HWND list, std::initializer_list<Column> columns) {
    SetWindowTheme(list, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    RECT client = {};
    GetClientRect(list, &client);
    // 列表填入数据后可能显示垂直滚动条，预留其宽度，避免同时出现水平滚动条。
    int width = client.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(list)) - 2;
    int index = 0;
    for (auto column : columns) {
        LVCOLUMNW value = {};
        value.mask      = LVCF_TEXT | LVCF_WIDTH;
        value.pszText   = const_cast<wchar_t*>(column.title);
        value.cx        = column.percent * width / 100;
        ListView_InsertColumn(list, index++, &value);
    }
}
inline void FitClient(HWND window, int width, int height) {
    RECT rect = {0, 0, Scale(window, width), Scale(window, height)};
    AdjustWindowRectExForDpi(&rect, GetWindowLongW(window, GWL_STYLE), FALSE, GetWindowLongW(window, GWL_EXSTYLE), GetDpiForWindow(window));
    SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER);
}
inline void Fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
}
// 同一列表复用一个绘图面。系统托盘有纯白图标，在白底上需要深色衬底。
class IconPainter {
    int                      cell, size;
    NativeHandles::ScreenDC  screen;
    NativeHandles::MemoryDC  dc{screen};
    void*                    pixels = nullptr;
    NativeHandles::GdiObject bitmap;
    struct Coverage {
        int dark = 0, light = 0, black = 0;
    };
    Coverage Measure() const {
        GdiFlush();
        const auto* data = static_cast<const RGBQUAD*>(pixels);
        Coverage    coverage;
        for (int i = 0; i < cell * cell; ++i) {
            const auto& pixel = data[i];
            if (pixel.rgbRed < 96 && pixel.rgbGreen < 96 && pixel.rgbBlue < 96)
                ++coverage.black;
            if (pixel.rgbRed < 185 || pixel.rgbGreen < 185 || pixel.rgbBlue < 185)
                ++coverage.dark;
            else
                ++coverage.light;
        }
        return coverage;
    }
    bool NeedsContrast(HICON icon, int inset, COLORREF background) {
        auto original = Measure();
        if (original.dark == 0)
            return true;
        // 黑色主体或本身有足够对比度的图标沿用原背景。
        if (original.black * 20 >= size * size || original.dark * 4 >= size * size)
            return false;
        // 少量深色像素可能只是角标。再用深色背景区分透明区与浅色主体。
        Fill(dc, {0, 0, cell, cell}, Muted);
        bool drawn = DrawIconEx(dc, inset, inset, icon, size, size, 0, nullptr, DI_NORMAL);
        if (drawn && Measure().light > original.dark)
            return true;
        Fill(dc, {0, 0, cell, cell}, background);
        DrawIconEx(dc, inset, inset, icon, size, size, 0, nullptr, DI_NORMAL);
        return false;
    }

  public:
    IconPainter(int cellSize, int iconSize) : cell(cellSize), size(iconSize), bitmap(NativeHandles::Dib(dc, cell, cell, 32, &pixels)) {}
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
            if (NeedsContrast(icon, inset, background)) {
                int margin  = inset > 2 ? inset / 2 : 0;
                int padding = margin ? inset : cell / 8;
                Fill(dc, {0, 0, cell, cell}, background);
                int saved = SaveDC(dc);
                SelectObject(dc, GetStockObject(DC_BRUSH));
                SelectObject(dc, GetStockObject(NULL_PEN));
                SetDCBrushColor(dc, Muted);
                RoundRect(dc, margin, margin, cell - margin + 1, cell - margin + 1, cell / 2, cell / 2);
                RestoreDC(dc, saved);
                int inner = cell - 2 * padding;
                DrawIconEx(dc, padding, padding, icon, inner, inner, 0, nullptr, DI_NORMAL);
            }
            // GDI 填充背景会清空 alpha，32 位图标却会写入 alpha。交给图像列表前
            // 统一为不透明的合成结果，否则只留下图案，衬底会再次变透明。
            GdiFlush();
            auto* data = static_cast<RGBQUAD*>(pixels);
            for (int i = 0; i < cell * cell; ++i)
                data[i].rgbReserved = 255;
        }
        return ImageList_Add(images, (HBITMAP)(HGDIOBJ)bitmap, nullptr);
    }
};
inline void InheritIcons(HWND window) {
    HWND owner = GetWindow(window, GW_OWNER);
    if (owner)
        for (int size : {ICON_BIG, ICON_SMALL}) {
            auto icon = SendMessageW(owner, WM_GETICON, size, 0);
            if (icon)
                SendMessageW(window, WM_SETICON, size, icon);
        }
}
} // namespace UiStyle
