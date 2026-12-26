#pragma once
#include <algorithm>
#include <cstdint>

namespace tg::ui {
// 逻辑像素按 96 DPI 换算，半像素向远离零的方向取整。
struct Scale {
    unsigned      dpi;
    constexpr int operator()(int pixels) const {
        auto product = std::int64_t{pixels} * dpi;
        return static_cast<int>((product + (product < 0 ? -48 : 48)) / 96);
    }
};
struct Rect {
    int left, top, right, bottom;
};
// 使用桌面坐标（副屏可以是负数）。窗口过大时保留左上角，便于拖动。
constexpr Rect FitToWorkArea(Rect work, int x, int y, int width, int height) {
    x = (std::max)(work.left, (std::min)(x, work.right - width));
    y = (std::max)(work.top, (std::min)(y, work.bottom - height));
    return {x, y, x + width, y + height};
}
} // namespace tg::ui
