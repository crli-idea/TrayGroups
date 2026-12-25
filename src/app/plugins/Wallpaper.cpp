#include "../../common/Win32.h"

#include "../../ui/WallpaperPage.h"
#include "../Application.h"

static void ReapplyWallpaper(Application& app) {
    std::wstring error;
    if (Wallpaper::Reapply(app.tray.root, error)) {
        WallpaperPage::Refresh(app.sheet.pages[MonitorsPage]);
    } else {
        app.LogError(error);
        MessageBoxW(app.window, error.c_str(), L"重新应用壁纸", MB_ICONWARNING);
    }
}

static const WallpaperApi settings{WallpaperPage::Initialize, WallpaperPage::Refresh, WallpaperPage::Destroy, WallpaperPage::Command,
                                   [](Wallpaper::Draft& draft, const std::wstring& directory, std::wstring& error, PortableIni::Transaction* update) {
                                       return draft.Apply(directory, error, update);
                                   }};
static constexpr MenuAction commands[]{
    {WallpaperCommand, L"显示器壁纸…", [](Application& app) { app.ShowSettings(MonitorsPage); }},
    {ReapplyWallpaperCommand, L"重新应用壁纸", ReapplyWallpaper},
};
const Plugin WallpaperPlugin{
    .id        = PluginId::Wallpaper,
    .key       = L"Wallpaper",
    .menu      = PluginMenu<commands>::Append,
    .command   = PluginMenu<commands>::Dispatch,
    .wallpaper = &settings,
};
