#pragma once
#include "../common/Win32.h"
#include "DynamicPlugins.h"
#include "FeatureApi.h"
#include <array>

#ifdef NATIVE_TEST_BUILD
extern const Plugin GroupsPlugin, ResourcesPlugin, CapturePlugin, WallpaperPlugin, SshfsPlugin, UpdatePlugin;
#endif
struct Application;

struct SettingsApis {
    const CaptureApi*   capture{};
    const WallpaperApi* wallpaper{};
};
constexpr UINT   PluginToggleBase = 3100;
constexpr size_t PluginCount      = static_cast<size_t>(PluginId::Count);
constexpr UINT   ToggleId(PluginId id) {
    return PluginToggleBase + static_cast<UINT>(id);
}

struct PluginSet {
    std::array<bool, PluginCount> flags{};
    PluginSet() { flags.fill(true); }
    bool Has(PluginId id) const { return flags[static_cast<size_t>(id)]; }
    bool operator==(const PluginSet&) const = default;
};

class Plugins {
    std::array<NativeHandles::Unique<HMODULE, FreeLibrary>, PluginCount> libraries;
    std::array<const Plugin*, PluginCount>                               features{};
    PluginSet                                                            enabled;
    unsigned                                                             calls{};
    bool                                                                 changing{};
    bool                                                                 Load(PluginId id, const std::wstring& root);
    void                                                                 Unload(PluginId id);
    bool                                                                 started{};

  public:
    DynamicPlugins extensions;
    Plugins();
    static bool     Reserved(const std::wstring& key);
    bool            InCallback() const { return calls || changing || extensions.Dispatching(); }
    SettingsApis    Apis() const;
    const GroupApi* Groups() const;
    struct Call {
        Plugins& owner;
        explicit Call(Plugins& plugins) : owner(plugins) { ++owner.calls; }
        ~Call() { --owner.calls; }
    };
    bool                   Has(PluginId id) const { return enabled.Has(id); }
    const PluginSet&       Enabled() const { return enabled; }
    static PluginSet       Read(const std::wstring& text);
    std::optional<int>     Helper(const std::wstring& args, const std::wstring& config);
    void                   Configure(Application& app, const std::wstring& text, bool reload);
    void                   AppendCommands(HMENU menu) const;
    void                   PopulatePanel(struct PanelWindow& panel) const;
    void                   AppendSwitches(HMENU menu) const;
    bool                   Command(Application& app, UINT command);
    std::optional<LRESULT> Message(Application& app, UINT msg, WPARAM w, LPARAM l);
    bool                   Busy() const;
    bool                   CanReconfigure(const Application& app) const;
    void                   PrepareStop();
    void                   Shutdown();
};
