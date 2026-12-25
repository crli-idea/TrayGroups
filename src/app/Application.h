#pragma once
#include "../ui/TrayPopup.h"
#include "AppEvents.h"
#include "Dialogs.h"
#include "Plugins.h"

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
    OpenPanelCommand,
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
    SettingsWindow      sheet;
    PanelWindow         panel;
    ResourceWindow      resources;
    HWND                window{};
    NativeHandles::Icon icon;
    UINT                taskbarCreated{};
    int                 refoldAttempts{};
    std::wstring        LoadSettings(bool reloadPlugins = false);
    bool                SaveSettings();
    bool                Forward(const TrayItem& identity, int action, POINT pos);
    void                CheckAfterClick();
    void                Shutdown(bool destroying);
    virtual void        OpenTrayPanel(POINT position = PanelAnchor());
    void                ShowGroups();
    // Host operations shared by the versioned, toolchain-matched feature DLLs.
    virtual void ShowSettings(int page = GroupsPage);
    virtual void RestoreAllOwnedIcons();
    virtual void ContinueRestoring();
    virtual void CancelRefold();
    virtual void HandleTrayCommand(UINT command);
    virtual void LogError(const std::wstring& message);
    virtual bool PluginBusy() const;
    void         RootMenu();
    LRESULT      Handle(HWND h, UINT msg, WPARAM w, LPARAM l);
};
