#pragma once
#include "../../plugins/Groups/GroupApi.h"
#include "../capture/CaptureTimer.h"
#include "../config/Profile.h"
#include "../ui/WallpaperPage.h"
#include "Plugins.h"

// 编辑会话只拥有草稿。写盘和壁纸提交都成功后，宿主才发布新规则。
struct SettingsDraft {
    TrayIdentity::Grouping           draft;
    CaptureTimer::Preferences        capture;
    Wallpaper::Draft                 wallpaper;
    std::vector<TrayItem>            icons;
    std::vector<TrayPanel::Decision> rows;
    PluginSet                        plugins;
    Config::Node                     baseline;
    GroupEditor                      Editor(const TraySession& session) { return {session, draft, icons, rows}; }
    struct Changes {
        bool saveConfig, refreshTray;
    };
    Changes Prepare(const TrayIdentity::Grouping& live, bool logging) {
        auto& config        = draft.config;
        config.position     = live.config.position;
        config.debugLogging = logging;
        bool grouping       = draft.RulesDiffer(live);
        return {grouping || config.panel != live.config.panel, grouping || draft.bindings != live.bindings};
    }
    enum class Result { Applied, RefreshTray, InvalidCapture, SaveFailed };
    // 所有页共享一次文件提交。失败时保留草稿，常驻规则和截图计时器继续使用原值。
    Result Apply(TrayIdentity::Grouping& live, bool logging, const std::wstring& path, const std::wstring& directory, std::wstring& error) {
        error.clear();
        Config::Transaction update(path);
        auto                timer      = plugins.Capture();
        auto                desktop    = plugins.Wallpaper();
        bool                reschedule = timer && capture != timer->preferences();
        if (reschedule && !timer->stage(capture, update.root[L"plugins"][L"capture"], error))
            return Result::InvalidCapture;
        auto changes = plugins.Has(PluginId::Groups) ? Prepare(live, logging) : Changes{};
        if (changes.saveConfig)
            draft.config.Stage(update.root[L"plugins"][L"groups"]);
        auto prepare        = [&] { return update.Prepare(error, &baseline); };
        auto commit         = [&] { return update.Commit(error); };
        bool savedWallpaper = desktop && wallpaper.Edited();
        if (savedWallpaper) {
            Wallpaper::Save save{update.root[L"plugins"][L"wallpaper"], prepare, commit};
            if (!desktop->apply(wallpaper, directory, error, &save))
                return Result::SaveFailed;
        } else if (!prepare() || !commit())
            return Result::SaveFailed;
        // 未编辑的插件可能已经被外部修改，不能用磁盘新值替换旧草稿的基线。
        if (changes.saveConfig)
            baseline[L"plugins"][L"groups"] = update.root.Plugin(L"groups");
        if (reschedule)
            baseline[L"plugins"][L"capture"] = update.root.Plugin(L"capture");
        if (savedWallpaper)
            baseline[L"plugins"][L"wallpaper"] = update.root.Plugin(L"wallpaper");
        if (reschedule) {
            timer->apply(capture);
            capture = timer->preferences();
        }
        if (changes.saveConfig)
            live.config = draft.config;
        if (changes.refreshTray)
            live.bindings = draft.bindings;
        return changes.refreshTray ? Result::RefreshTray : Result::Applied;
    }
};
