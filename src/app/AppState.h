#pragma once
#include "AppLifecycle.h"
#include "SettingsDraft.h"
#include <commctrl.h>

using ImageListOwner = NativeHandles::Unique<HIMAGELIST, ImageList_Destroy>;
enum SettingsPage { GroupsPage, AppearancePage, CapturePage, AdvancedPage, MonitorsPage, AboutPage, SettingsPageCount };
struct SettingsWindow : SettingsDraft {
    HWND                  window{}, pages[SettingsPageCount]{}, list{}, group{}, fold{}, scope{}, match{};
    bool                  editing = false, filling = false;
    std::vector<TrayItem> icons;
    ImageListOwner        images{};
};
struct PanelWindow {
    HWND                                       window{}, list{};
    ImageListOwner                             images{};
    NativeHandles::Unique<HFONT, DeleteObject> font{};
    int                                        pending = -1;
    std::vector<TrayItem>                      icons;
};
struct RecoveryState {
    std::wstring          path, legacyPath;
    std::vector<Hidden>   records;
    NativeHandles::Handle guard;
    bool                  healthy = true;
    bool                  HasLegacy() const { return !legacyPath.empty() && legacyPath != path; }
};
// 进程内只有一个宿主。关闭设置或弹窗只能清理对应窗口，不能清空常驻绑定和恢复记录。
struct AppState {
    AppLifecycle           lifecycle;
    TrayIdentity::Grouping rules;
    std::vector<TrayItem>  icons;
    RecoveryState          recovery;
    SettingsWindow         sheet;
    PanelWindow            panel;
    struct Resources {
        HWND      window{}, text{};
        double    lastCpu  = 0;
        ULONGLONG lastTick = 0;
    } resources;
    HWND                window{}, openedOverflow{};
    NativeHandles::Icon icon;
    HFONT               font{};
    std::wstring        root, ini, lastError;
    UINT                taskbarCreated{};
    int                 refoldAttempts     = 0;
    unsigned            forwardingFailures = 0;
    bool                refreshing = false, registered = false;
};
