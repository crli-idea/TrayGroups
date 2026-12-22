#pragma once
#include "SettingsDraft.h"
#include "TraySession.h"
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
// 进程内只有一个宿主。关闭设置或弹窗只能清理对应窗口，不能清空常驻绑定和恢复记录。
struct Application : TraySession {
    SettingsWindow sheet;
    PanelWindow    panel;
    struct Resources {
        HWND      window{}, text{};
        double    lastCpu  = 0;
        ULONGLONG lastTick = 0;
    } resources;
    HWND                window{}, openedOverflow{};
    NativeHandles::Icon icon;
    HFONT               font{};
    UINT                taskbarCreated{};
    int                 refoldAttempts     = 0;
    unsigned            forwardingFailures = 0;
    bool                refreshing = false, registered = false;
    void                Refresh(bool restore = false);
    bool                Forward(const TrayItem& identity, int action, POINT pos);
    bool                Dispatch(const TrayItem& item, int action, POINT pos);
    void                CheckAfterClick();
    void                CloseMenuOverflow();
    void                SyncNotifications();
    void                DeleteNotifications();

  private:
    bool PrepareMenuAnchor(const TrayItem& item);
};
