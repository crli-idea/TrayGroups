#pragma once
#include "../capture/CaptureTimer.h"
#include "../config/PortableIni.h"
#include "../session/TraySession.h"
#include "../wallpaper/DesktopWallpaper.h"
#include "Plugins.h"

// 编辑会话只拥有草稿。写盘和壁纸提交都成功后，宿主才发布新规则。
struct SettingsDraft {
    TrayIdentity::Grouping           draft;
    CaptureTimer::Preferences        capture;
    Wallpaper::Draft                 wallpaper;
    std::vector<TrayItem>            icons;
    std::vector<TrayPanel::Decision> rows;
    PluginSet                        plugins;
#ifdef NATIVE_TEST_BUILD
    SettingsApis apis{CapturePlugin.capture, WallpaperPlugin.wallpaper};
#else
    SettingsApis apis{};
#endif
    void Populate(const TraySession& session, std::vector<TrayItem> scan) {
        session.Match(draft, scan);
        auto model = TrayPanel::Build(std::move(scan), draft.config);
        icons      = std::move(model.icons);
        rows       = std::move(model.rows);
    }
    TrayIdentity::EditResult Assign(const TraySession& session, TrayIdentity::Scope kind, const std::wstring& group,
                                    const std::vector<int>& selected) {
        auto live   = kind == TrayIdentity::Scope::Icon && !selected.empty() ? session.ScanIcons(false) : std::vector<TrayItem>{};
        auto result = draft.Assign(kind, group, selected, icons, live);
        if (result == TrayIdentity::EditResult::Applied) {
            session.Match(draft, icons);
            rows.clear();
            for (const auto& icon : icons)
                rows.push_back(TrayPanel::Decide(icon, draft.config));
        }
        return result;
    }
    std::optional<TrayItem> Inspect(const TraySession& session, size_t row) const {
        if (row >= icons.size())
            return {};
        auto live    = session.ScanIcons(false);
        auto preview = draft;
        session.Match(preview, live);
        for (auto& item : live)
            if (TrayIdentity::SameRuntime(item, icons[row])) {
                TrayPanel::ApplyHint(item, draft.config);
                return std::move(item);
            }
        return {};
    }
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
    Result Apply(TrayIdentity::Grouping& live, bool logging, const std::wstring& ini, const std::wstring& directory, std::wstring& error) {
        error.clear();
        PortableIni::Transaction update(ini);
        bool                     reschedule = plugins.Has(PluginId::Capture) && capture != apis.capture->preferences();
        if (reschedule && !apis.capture->stage(capture, update.text, error))
            return Result::InvalidCapture;
        auto changes = plugins.Has(PluginId::Groups) ? Prepare(live, logging) : Changes{};
        if (changes.saveConfig)
            update.text = draft.config.Merge(update.text);
        bool saved = plugins.Has(PluginId::Wallpaper) ? apis.wallpaper->apply(wallpaper, directory, error, &update) : update.Save(error);
        if (!saved)
            return Result::SaveFailed;
        if (reschedule)
            apis.capture->apply(capture);
        if (changes.saveConfig)
            live.config = draft.config;
        if (changes.refreshTray)
            live.bindings = draft.bindings;
        return changes.refreshTray ? Result::RefreshTray : Result::Applied;
    }
};
