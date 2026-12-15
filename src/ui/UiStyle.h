#pragma once
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <initializer_list>
#include "TraySettingsIds.h"
#include "../common/NativeHandles.h"

// 对话框使用系统主题。只为图标和 T 面板提供绘图辅助。
namespace UiStyle {
inline constexpr COLORREF Muted = RGB(83, 102, 118), White = RGB(255, 255, 255),
                          Teal = RGB(49, 161, 139);
inline int Scale(HWND window, int value) {
    return MulDiv(value, GetDpiForWindow(window), 96);
}
struct Column {
    const wchar_t *title;
    int percent;
};
inline void InitColumns(HWND list, std::initializer_list<Column> columns) {
    SetWindowTheme(list, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(list,
                                      LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    RECT client = {};
    GetClientRect(list, &client);
    // 列表填入数据后可能显示垂直滚动条，预留其宽度，避免同时出现水平滚动条。
    int width = client.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(list)) - 2;
    int index = 0;
    for (auto column : columns) {
        LVCOLUMNW value = {};
        value.mask = LVCF_TEXT | LVCF_WIDTH;
        value.pszText = const_cast<wchar_t *>(column.title);
        value.cx = column.percent * width / 100;
        ListView_InsertColumn(list, index++, &value);
    }
}
inline void FitClient(HWND window, int width, int height) {
    RECT rect = {0, 0, Scale(window, width), Scale(window, height)};
    AdjustWindowRectExForDpi(&rect, GetWindowLongW(window, GWL_STYLE), FALSE,
                             GetWindowLongW(window, GWL_EXSTYLE), GetDpiForWindow(window));
    SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOMOVE | SWP_NOZORDER);
}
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
