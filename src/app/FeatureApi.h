#pragma once
#include "../common/Win32.h"
#include "../config/Node.h"
#include "../ui/TraySettingsIds.h"
#include "AppEvents.h"
#include <optional>
#include <span>

enum SettingsPage { GroupsPage, AppearancePage, CapturePage, AdvancedPage, MonitorsPage, AboutPage, SettingsPageCount };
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

struct ResourceStats {
    size_t                groups, icons, folded;
    unsigned              failures;
    std::optional<SIZE_T> peak;
    std::wstring          lastError;
};
// 内部 DLL 只借用宿主服务；不能持有其他 DLL 的对象或回调。
struct FeatureHost {
    virtual HWND                Window() const                        = 0;
    virtual HWND                Settings() const                      = 0;
    virtual HWND                Page(int page) const                  = 0;
    virtual const std::wstring& Root() const                          = 0;
    virtual bool                Running() const                       = 0;
    virtual bool                PluginBusy() const                    = 0;
    virtual ResourceStats       Stats() const                         = 0;
    virtual void                ShowSettings(int page)                = 0;
    virtual void                LogError(const std::wstring& message) = 0;
    virtual LRESULT             RequestExit()                         = 0;
    virtual Config::Node        WallpaperSettings() const             = 0;
    virtual void                RefreshStatus()                       = 0;
};

struct CaptureApi;
struct WallpaperApi;
struct GroupApi;
// A command's label and handler share one ID. The table stays inside its DLL.
struct MenuAction {
    UINT           id;
    const wchar_t* title;
    void (*run)(FeatureHost&);
    const wchar_t* button{};
};
enum class PluginId { Groups, Resources, Capture, Wallpaper, Sshfs, Update, Count };
// Each adapter owns its menu, command IDs and lifecycle. Only enabled adapters
// receive events. The host keeps the recovery journal alive through shutdown.
struct Plugin {
    PluginId id;
    const wchar_t* (*validate)(const Config::Node&) = nullptr;
    std::span<const MenuAction> actions{};
    void (*menu)(HMENU) = nullptr;
    // 每次启用只启动一次。手动重载配置时保留运行状态，不重复注册资源。
    void (*start)(FeatureHost&, const Config::Node&)                      = nullptr;
    void (*reload)(FeatureHost&, const Config::Node&)                     = nullptr;
    void (*stop)()                                                        = nullptr;
    std::optional<LRESULT> (*message)(FeatureHost&, UINT, WPARAM, LPARAM) = nullptr;
    bool (*busy)()                                                        = nullptr;
    bool (*preventUnload)()                                               = nullptr;
    void (*prepareStop)()                                                 = nullptr;
    int (*helper)(const std::wstring&, const Config::Node&)               = nullptr;
    const CaptureApi*   capture{};
    const WallpaperApi* wallpaper{};
    const GroupApi*     groups{};
};
