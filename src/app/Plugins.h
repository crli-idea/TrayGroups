#pragma once
#include "../common/Win32.h"
#include <array>
#include <optional>

struct Application;
struct PanelWindow;
enum class PluginId { Groups, Resources, Capture, Wallpaper, Sshfs, Update, Count };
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

// Each adapter owns its menu, command IDs and lifecycle. Only enabled adapters
// receive events. The host keeps the recovery journal alive through shutdown.
struct Plugin {
    PluginId       id;
    const wchar_t* key;
    const wchar_t* title;
    void (*menu)(const Application&, HMENU)                                = nullptr;
    bool (*command)(Application&, UINT)                                    = nullptr;
    const wchar_t* configurationHint                                       = L"请先在 groups.ini 中配置插件所需的参数。";
    bool (*configured)(const std::wstring&)                                = nullptr;
    void (*configure)(Application&, const std::wstring&, bool start)       = nullptr;
    void (*stop)(Application&)                                             = nullptr;
    std::optional<LRESULT> (*message)(Application&, UINT, WPARAM, LPARAM)  = nullptr;
    bool (*busy)()                                                         = nullptr;
    void (*prepareStop)(Application&)                                      = nullptr;
    void (*panel)(PanelWindow&, const PluginSet&)                          = nullptr;
    std::optional<int> (*helper)(const std::wstring&, const std::wstring&) = nullptr;
};

extern const Plugin GroupsPlugin, ResourcesPlugin, CapturePlugin, WallpaperPlugin, SshfsPlugin, UpdatePlugin;
class Plugins {
    PluginSet enabled;
    bool      started{};

  public:
    Plugins();
    bool                      Has(PluginId id) const { return enabled.Has(id); }
    const PluginSet&          Enabled() const { return enabled; }
    static PluginSet          Read(const std::wstring& text);
    static std::optional<int> Helper(const std::wstring& args, const std::wstring& config);
    void                      Configure(Application& app, const std::wstring& text, bool reload);
    void                      AppendCommands(const Application& app, HMENU menu) const;
    void                      AppendSwitches(HMENU menu) const;
    void                      PopulatePanel(PanelWindow& panel) const;
    bool                      Command(Application& app, UINT command);
    std::optional<LRESULT>    Message(Application& app, UINT msg, WPARAM w, LPARAM l) const;
    bool                      Busy() const;
    void                      PrepareStop(Application& app);
    void                      Shutdown(Application& app);
};
