#pragma once
#include <windows.h>

#include "TraySettingsIds.h"
#include <commctrl.h>
#include <initializer_list>
#include <uxtheme.h>
// 对话框使用系统主题。只为图标和 T 面板提供绘图辅助。
namespace UiStyle {
inline int Scale(HWND window, int value) {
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
