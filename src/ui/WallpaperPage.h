#pragma once
#include "../wallpaper/DesktopWallpaper.h"
namespace WallpaperPage {
void Initialize(HWND page, const std::wstring& directory, Wallpaper::Draft& draft);
// 测试与热插拔使用同一条刷新路径；刷新保留仍连接且身份相同的未应用图片。
void    Refresh(HWND page);
void    Destroy(HWND page);
INT_PTR Command(HWND page, WPARAM command, const Config::Node& options);
#ifdef NATIVE_TEST_BUILD
extern std::wstring (*testBrowse)(HWND, const std::wstring&);
#endif
} // namespace WallpaperPage

struct WallpaperApi {
    decltype(&WallpaperPage::Initialize) initialize;
    decltype(&WallpaperPage::Refresh)    refresh;
    decltype(&WallpaperPage::Destroy)    destroy;
    decltype(&WallpaperPage::Command)    command;
    bool (*apply)(Wallpaper::Draft&, const std::wstring&, std::wstring&, Wallpaper::Save*);
};
