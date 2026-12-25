#pragma once
#include "../ui/TrayPopup.h"
#include "AppEvents.h"
#include "Dialogs.h"
#include "Plugins.h"
#include "SshfsWatch.h"

enum TrayMenuCommand : UINT {
    SettingsCommand = 1,
    ReloadCommand   = 4,
    ExitCommand     = 6,
    EditConfigCommand,
    OpenLogCommand,
    ToggleLogCommand,
    WallpaperCommand,
    ReapplyWallpaperCommand,
    PauseWatchCommand,
    PauseCommand            = 2102,
    CaptureResourcesCommand = 2104
};
#ifdef NATIVE_TEST_BUILD
inline void (*testOpenTrayText)(const std::wstring&) = nullptr;
#endif
struct Application;
HMENU CreateRootMenu(const Application& app);
HICON MakeAppIcon();
// 宿主负责窗口和计时。托盘会话不依赖这些窗口的创建顺序。
struct Application {
    TraySession         tray;
    Plugins             plugins;
    SshfsWatch          watch;
    SettingsWindow      sheet;
    PanelWindow         panel;
    ResourceWindow      resources;
    HWND                window{};
    NativeHandles::Icon icon;
    UINT                taskbarCreated{};
    int                 refoldAttempts{};
    bool                registered{}, resumeWatch{};
    std::wstring        LoadSettings(bool reloadPlugins = false);
    bool                SaveSettings();
    bool                Forward(const TrayItem& identity, int action, POINT pos);
    void                CheckAfterClick();
    void                StartTray(bool restore);
    void                Shutdown(bool destroying);
    void                SyncNotifications(bool show = true);
    void                OpenTrayPanel(POINT position = PanelAnchor());
    void                ShowGroups();
    void                ShowSettings(int page = GroupsPage) {
        panel.Close();
        sheet.Show(tray, window, icon, page, plugins.Enabled());
    }
    void    RestoreAllOwnedIcons();
    void    ContinueRestoring();
    void    CancelRefold();
    void    RootMenu();
    void    HandleTrayCommand(UINT command);
    LRESULT Handle(HWND h, UINT msg, WPARAM w, LPARAM l);
};
