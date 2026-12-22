#pragma once
#include "../capture/CaptureTimer.h"
#include "../tray/TrayIdentity.h"

// 编辑会话只拥有草稿。写盘和壁纸提交都成功后，宿主才发布新规则。
struct SettingsDraft {
    TrayIdentity::Grouping    draft;
    CaptureTimer::Preferences capture;
    struct Changes {
        bool saveConfig, refreshTray;
    };
    bool CaptureChanged(const CaptureTimer::Preferences& next) const {
        return next.directory != capture.directory || next.format != capture.format || next.intervalMinutes != capture.intervalMinutes;
    }
    Changes Prepare(const TrayIdentity::Grouping& live, bool logging) {
        auto& config                = draft.config;
        config.settingsX            = live.config.settingsX;
        config.settingsY            = live.config.settingsY;
        config.haveSettingsPosition = live.config.haveSettingsPosition;
        config.debugLogging         = logging;
        const auto &a = config.panel, &b = live.config.panel;
        bool        grouping   = draft.RulesDiffer(live);
        bool        appearance = a.width != b.width || a.iconSize != b.iconSize || a.columns != b.columns || a.showNames != b.showNames ||
                                 a.showCapture != b.showCapture || a.groupOrder != b.groupOrder;
        return {grouping || appearance, grouping || draft.BindingsDiffer(live)};
    }
};
