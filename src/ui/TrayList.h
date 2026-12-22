#pragma once
#include "../tray/TrayTypes.h"
#include "UiStyle.h"
#include <shellapi.h>
#include <vector>
namespace UiStyle {
inline constexpr COLORREF Muted = RGB(83, 102, 118), White = RGB(255, 255, 255);
inline void               SetIconTip(LPARAM data, const std::vector<TrayItem>& icons, bool includeProcess) {
    auto& tip = *(NMLVGETINFOTIPW*)data;
    if ((size_t)tip.iItem >= icons.size())
        return;
    auto& icon = icons[tip.iItem];
    auto  text = icon.tip.empty() ? icon.process : includeProcess ? icon.process + L"\r\n" + icon.tip : icon.tip;
    wcsncpy_s(tip.pszText, tip.cchTextMax, text.c_str(), _TRUNCATE);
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
    // 图像列表复制像素后，快照只保留元数据。系统默认图标仅借用。
    int Add(HIMAGELIST list, TrayItem& item) {
        auto image = std::move(item.image);
        if (!image && !item.path.empty()) {
            HICON extracted = nullptr;
            if (ExtractIconExW(item.path.c_str(), 0, nullptr, &extracted, 1))
                image = extracted;
        }
        return Add(list, image ? (HICON)image : LoadIconW(nullptr, IDI_APPLICATION), GetSysColor(COLOR_WINDOW));
    }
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
} // namespace UiStyle
