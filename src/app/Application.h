#pragma once
#include "../../plugins/Groups/GroupApi.h"
#include "../../plugins/Groups/TrayPopup.h"
#include "AppEvents.h"
#include "Dialogs.h"
#include "Plugins.h"

#ifdef NATIVE_TEST_BUILD
inline void (*testOpenTrayText)(const std::wstring&) = nullptr;
#endif
struct Application;
HMENU CreateRootMenu(const Application& app);
HICON MakeAppIcon();
// 宿主负责窗口和计时。托盘会话不依赖这些窗口的创建顺序。
struct Application final : FeatureHost {
    TraySession                 tray;
    Plugins                     plugins;
    SettingsWindow              sheet;
    PanelWindow                 panel;
    HWND                        window{};
    NativeHandles::Icon         icon;
    UINT                        taskbarCreated{};
    int                         refoldAttempts{};
    std::optional<Config::Node> LoadSettings(bool reloadPlugins = false);
    bool                        Forward(const TrayItem& identity, int action, POINT pos);
    void                        Shutdown(bool destroying);
    void                        OpenTrayPanel(POINT position = PanelAnchor());
    void                        ShowGroups();
    void                        PauseFolding();
    void                        RestoreAllOwnedIcons();
    void                        ContinueRestoring();
    void                        CancelRefold();
    void                        DisableGroups();
    GroupContext                GroupState() { return {tray, window, refoldAttempts, panel.window || sheet.window}; }
    Config::Node                WallpaperSettings() const override {
        Config::Node doc;
        Config::Read(tray.profilePath, doc);
        return doc.Plugin(L"wallpaper");
    }
    HWND                Window() const override { return window; }
    HWND                Settings() const override { return sheet.window; }
    HWND                Page(int page) const override { return page >= 0 && page < SettingsPageCount ? sheet.pages[page] : nullptr; }
    const std::wstring& Root() const override { return tray.root; }
    bool                Running() const override { return tray.phase == TraySession::Phase::Running; }
    bool                PluginBusy() const override { return plugins.Busy(); }
    ResourceStats       Stats() const override;
    void                ShowSettings(int page = GroupsPage) override;
    void                HandleTrayCommand(UINT command);
    void                LogError(const std::wstring& message) override { tray.LogError(message); }
    LRESULT             RequestExit() override;
    void                RefreshStatus() override;
    void                RootMenu();
    LRESULT             Handle(HWND h, UINT msg, WPARAM w, LPARAM l);
};
