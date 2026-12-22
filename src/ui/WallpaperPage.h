#pragma once
namespace PortableIni {
class Transaction;
}
#include "../wallpaper/DesktopWallpaper.h"
namespace WallpaperPage {
void Initialize(HWND page, const std::wstring& directory);
bool Apply(HWND page, std::wstring& error, PortableIni::Transaction* update = nullptr);
// 测试与热插拔使用同一条刷新路径；刷新保留仍连接且身份相同的未应用图片。
void    Refresh(HWND page);
void    Destroy(HWND page);
INT_PTR Command(HWND page, WPARAM command);
#ifdef NATIVE_TEST_BUILD
extern std::wstring (*testBrowse)(HWND, const std::wstring&);
#endif
} // namespace WallpaperPage
