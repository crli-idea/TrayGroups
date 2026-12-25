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
const Plugin              WallpaperPlugin{
    .id  = PluginId::Wallpaper,
    .key = L"Wallpaper",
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
    .wallpaper = &settings,
};
