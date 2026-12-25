#include "../../common/Win32.h"
#include "../../ui/WallpaperPage.h"
#include "../FeatureApi.h"

static void ReapplyWallpaper(FeatureHost& app) {
    std::wstring error;
    if (Wallpaper::Reapply(app.Root(), error, app.WallpaperSettings())) {
        WallpaperPage::Refresh(app.Page(MonitorsPage));
    } else {
        app.LogError(error);
        MessageBoxW(app.Window(), error.c_str(), L"重新应用壁纸", MB_ICONWARNING);
    }
}

static const WallpaperApi   settings{WallpaperPage::Initialize, WallpaperPage::Refresh, WallpaperPage::Destroy, WallpaperPage::Command,
                                     [](Wallpaper::Draft& draft, const std::wstring& directory, std::wstring& error, Wallpaper::Save* update) {
                                       return draft.Apply(directory, error, update);
                                     }};
static constexpr MenuAction commands[]{
    {WallpaperCommand, L"显示器壁纸…", [](FeatureHost& app) { app.ShowSettings(MonitorsPage); }},
    {ReapplyWallpaperCommand, L"重新应用壁纸", ReapplyWallpaper},
};
extern const Plugin WallpaperPlugin{
    .id        = PluginId::Wallpaper,
    .actions   = commands,
    .wallpaper = &settings,
};
