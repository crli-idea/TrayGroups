#pragma once
#include "../common/Win32.h"

#include "../common/PluginApi.h"
#include "../common/tg/win32/NativeHandles.h"
#include "FeatureApi.h"
#include "Manifest.h"
#include <array>
#include <map>
#include <memory>

struct Application;
struct PanelWindow;
inline constexpr UINT   PluginToggleBase = 3100, TrayIconToggle = 3200;
inline constexpr size_t PluginCount = static_cast<size_t>(PluginId::Count);
constexpr UINT          ToggleId(PluginId id) {
    return PluginToggleBase + static_cast<UINT>(id);
}

// 只在 DLL 存活期间借用。卸载前先关闭持有快照的窗口。
struct PluginSet {
    std::array<const Plugin*, PluginCount> items{};
    const Plugin*                          Get(PluginId id) const { return items[static_cast<size_t>(id)]; }
    bool                                   Has(PluginId id) const { return Get(id) != nullptr; }
    bool                                   operator==(const PluginSet&) const = default;
    const CaptureApi*                      Capture() const {
        auto p = Get(PluginId::Capture);
        return p ? p->capture : nullptr;
    }
    const WallpaperApi* Wallpaper() const {
        auto p = Get(PluginId::Wallpaper);
        return p ? p->wallpaper : nullptr;
    }
    const GroupApi* Groups() const {
        auto p = Get(PluginId::Groups);
        return p ? p->groups : nullptr;
    }
};

class Plugins {
    enum class State { Off, Running, Stopping, Failed };
    struct Module {
        std::wstring                                key, title;
        UINT                                        command;
        NativeHandles::Unique<HMODULE, FreeLibrary> library{};
        const Plugin*                               feature{};
        const TG_PluginV3*                          extension{};
        State                                       state{};
        std::unique_ptr<Extensions::Manifest>       manifest;
        Config::Node                                values;
        size_t                                      Index() const { return command - PluginToggleBase; }
        PluginId                                    Id() const { return static_cast<PluginId>(Index()); }
        bool                                        External() const { return command >= TrayIconToggle; }
        bool                                        Loaded() const { return feature || extension; }
        bool                                        Requested(const Config::Node& options) const {
            return options.Flag(L"enabled", External() ? command == TrayIconToggle : Id() != PluginId::Sshfs);
        }
        std::wstring Open(Application& app, const std::wstring& file = {});
        std::wstring Load(Application& app, const Config::Node& options);
        void         Activate(Application& app, const Config::Node& options);
        void         PrepareStop();
        void         Unload(bool failed = false);
    };
    // 顺序同时决定菜单和启动顺序；关闭时反向遍历。
    Module builtins[PluginCount]{
        {L"Resources", L"资源占用", ToggleId(PluginId::Resources)},   {L"Capture", L"定时截图", ToggleId(PluginId::Capture)},
        {L"Wallpaper", L"显示器壁纸", ToggleId(PluginId::Wallpaper)}, {L"SSHFS", L"SSHFS 自动恢复", ToggleId(PluginId::Sshfs)},
        {L"Update", L"检查更新", ToggleId(PluginId::Update)},         {L"Groups", L"图标分组与隐藏", ToggleId(PluginId::Groups)},
    };
    std::map<std::wstring, Module> extensions;
    UINT                           nextCommand = TrayIconToggle + 1;
    PluginSet                      enabled;
    unsigned                       calls{};
    bool                           initialized{}, editing{};
    void                           Editor(Application& app, const Extensions::Manifest& spec);
    void                           Publish(Application& app, PluginSet next, const Config::Node& profile, bool reload);
    bool                           Toggle(Application& app, Module& item, std::optional<bool> requested = {});

  public:
    Plugins();
    int  RunGroups(Application& app, const std::wstring& command = {}, HWND existing = nullptr);
    bool InCallback() const { return calls != 0; }
    struct Call {
        Plugins& owner;
        explicit Call(Plugins& plugins) : owner(plugins) { ++owner.calls; }
        ~Call() { --owner.calls; }
    };
    const PluginSet&            Enabled() const { return enabled; }
    std::optional<int>          Helper(Application& app, const std::wstring& args);
    const Extensions::Manifest* Find(const std::wstring& id) const;
    std::wstring                List(const Config::Node& profile) const;
    bool                        Invoke(const std::wstring& id, const std::wstring& action);
    bool                        Switch(Application& app, const std::wstring& id, bool on);
    void                        Changed(const std::wstring& id, const Config::Node& node);
    bool                        Editing() const { return editing; }
    void                        Scan(const std::wstring& root);
    void                        Configure(Application& app, const Config::Node& profile, bool reload);
    void                        AppendToMenu(HMENU menu) const;
    void                        PopulatePanel(PanelWindow& panel) const;
    void                        Command(Application& app, UINT command);
    std::optional<LRESULT>      Message(Application& app, UINT msg, WPARAM w, LPARAM l);
    void                        Notify(UINT event, WPARAM w = 0, LPARAM l = 0);
    bool                        TrayActive() const;
    bool                        Busy() const;
    bool                        CanReconfigure(const Application& app) const;
    void                        PrepareStop();
    void                        Shutdown();
};
