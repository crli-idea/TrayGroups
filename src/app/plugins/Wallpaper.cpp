#include "../../common/Win32.h"

#include "../../ui/WallpaperPage.h"
#include "../Application.h"

static void ReapplyWallpaper(Application& app) {
    std::wstring error;
    if (Wallpaper::Reapply(app.tray.root, error)) {
        WallpaperPage::Refresh(app.sheet.pages[MonitorsPage]);
    } else {
        app.tray.LogError(error);
        MessageBoxW(app.window, error.c_str(), L"重新应用壁纸", MB_ICONWARNING);
    }
}

const Plugin WallpaperPlugin{
    .id    = PluginId::Wallpaper,
    .key   = L"Wallpaper",
    .title = L"显示器壁纸",
    .menu =
        [](const Application&, HMENU menu) {
            AppendMenuW(menu, MF_STRING, WallpaperCommand, L"显示器壁纸…");
            AppendMenuW(menu, MF_STRING, ReapplyWallpaperCommand, L"重新应用壁纸");
        },
    .command =
        [](Application& app, UINT id) {
            if (id == WallpaperCommand)
                app.ShowSettings(MonitorsPage);
            else if (id == ReapplyWallpaperCommand)
                ReapplyWallpaper(app);
            else
                return false;
            return true;
        },
};
