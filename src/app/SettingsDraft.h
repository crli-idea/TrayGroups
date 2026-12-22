#pragma once
#include "../capture/CaptureTimer.h"
#include "../config/PortableIni.h"
#include "../tray/TrayIdentity.h"
#include "../wallpaper/DesktopWallpaper.h"

// 编辑会话只拥有草稿。写盘和壁纸提交都成功后，宿主才发布新规则。
struct SettingsDraft {
    TrayIdentity::Grouping    draft;
    CaptureTimer::Preferences capture;
    Wallpaper::Draft          wallpaper;
    struct Changes {
        bool saveConfig, refreshTray;
    };
    Changes Prepare(const TrayIdentity::Grouping& live, bool logging) {
        auto& config        = draft.config;
        config.position     = live.config.position;
        config.debugLogging = logging;
        bool grouping       = draft.RulesDiffer(live);
        return {grouping || config.panel != live.config.panel, grouping || draft.BindingsDiffer(live)};
    }
    enum class Result { Applied, RefreshTray, InvalidCapture, SaveFailed };
    // 所有页共享一次文件提交。失败时保留草稿，常驻规则和截图计时器继续使用原值。
    Result Apply(TrayIdentity::Grouping& live, bool logging, const std::wstring& ini, const std::wstring& directory, std::wstring& error) {
        error.clear();
        PortableIni::Transaction update(ini);
        bool                     reschedule = capture != CaptureTimer::GetPreferences();
        if (reschedule && !CaptureTimer::StagePreferences(capture, update.text, error))
            return Result::InvalidCapture;
        auto changes = Prepare(live, logging);
        if (changes.saveConfig)
            update.text = draft.config.Merge(update.text);
        bool saved = wallpaper.Edited() ? wallpaper.Apply(directory, error, &update) : update.Save(error);
        if (!saved)
            return Result::SaveFailed;
        if (reschedule)
            CaptureTimer::ApplyPreferences(capture);
        if (changes.saveConfig)
            live.config = draft.config;
        if (changes.refreshTray)
            live.bindings = draft.bindings;
        return changes.refreshTray ? Result::RefreshTray : Result::Applied;
    }
};
