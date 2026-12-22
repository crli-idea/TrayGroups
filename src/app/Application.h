#pragma once
#include "../ui/TrayPopup.h"
#include "SettingsDraft.h"

enum SettingsPage { GroupsPage, AppearancePage, CapturePage, AdvancedPage, MonitorsPage, AboutPage, SettingsPageCount };
struct SettingsWindow : SettingsDraft {
    HWND           window{}, pages[SettingsPageCount]{}, list{}, group{}, fold{}, scope{}, match{};
    bool           editing = false, filling = false;
    ImageListOwner images{};
};
// 进程内只有一个宿主。关闭设置或弹窗只能清理对应窗口，不能清空常驻绑定和恢复记录。
struct Application : TraySession {
    SettingsWindow sheet;
    PanelWindow    panel;
    struct Resources {
        HWND      window{};
        double    lastCpu  = 0;
        ULONGLONG lastTick = 0;
    } resources;
    HWND                window{};
    NativeHandles::Icon icon;
    UINT                taskbarCreated{};
    int                 refoldAttempts = 0;
    bool                registered     = false;
    bool                Forward(const TrayItem& identity, int action, POINT pos);
    void                CheckAfterClick();
    void                SyncNotifications();
    void                DeleteNotifications();
};
