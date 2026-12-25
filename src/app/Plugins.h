#pragma once
#include "../common/Win32.h"
#include "../capture/CaptureTimer.h"
#include "../ui/WallpaperPage.h"
#include "DynamicPlugins.h"
#include <array>
#include <optional>

struct Application;
struct PanelWindow;
struct TrayItem;

// A command's label and handler share one ID. The table stays inside its DLL.
struct MenuAction {
    UINT           id;
    const wchar_t* title;
    void (*run)(Application&);
};
template <const auto& actions> struct PluginMenu {
    static void Append(const Application&, HMENU menu) {
        for (const auto& action : actions)
            AppendMenuW(menu, MF_STRING, action.id, action.title);
    }
    static bool Dispatch(Application& app, UINT id) {
        auto action = std::ranges::find(actions, id, &MenuAction::id);
        if (action == std::end(actions))
            return false;
        action->run(app);
        return true;
    }
};

struct CaptureApi {
    decltype(&CaptureTimer::GetPreferences)   preferences;
    decltype(&CaptureTimer::StagePreferences) stage;
    decltype(&CaptureTimer::ApplyPreferences) apply;
    decltype(&CaptureTimer::StatusText)       status;
};
struct WallpaperApi {
    decltype(&WallpaperPage::Initialize) initialize;
    decltype(&WallpaperPage::Refresh)    refresh;
    decltype(&WallpaperPage::Destroy)    destroy;
    decltype(&WallpaperPage::Command)    command;
    bool (*apply)(Wallpaper::Draft&, const std::wstring&, std::wstring&, PortableIni::Transaction*);
};
struct SettingsApis {
    const CaptureApi*   capture{};
    const WallpaperApi* wallpaper{};
};
struct GroupApi {
    bool (*forward)(Application&, const TrayItem&, int, POINT);
    void (*checkAfterClick)(Application&);
    void (*show)(Application&);
};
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
    void (*menu)(const Application&, HMENU)                                = nullptr;
    bool (*command)(Application&, UINT)                                    = nullptr;
    void (*configure)(Application&, const std::wstring&, bool start)       = nullptr;
    void (*stop)(Application&)                                             = nullptr;
    std::optional<LRESULT> (*message)(Application&, UINT, WPARAM, LPARAM)  = nullptr;
    bool (*busy)()                                                         = nullptr;
    bool (*preventUnload)()                                                = nullptr;
    void (*prepareStop)(Application&)                                      = nullptr;
    void (*panel)(PanelWindow&, const PluginSet&)                          = nullptr;
    std::optional<int> (*helper)(const std::wstring&, const std::wstring&) = nullptr;
    const CaptureApi*   capture{};
    const WallpaperApi* wallpaper{};
    const GroupApi*     groups{};
};

extern const Plugin GroupsPlugin, ResourcesPlugin, CapturePlugin, WallpaperPlugin, SshfsPlugin, UpdatePlugin;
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
    void                   AppendCommands(const Application& app, HMENU menu) const;
    void                   AppendSwitches(HMENU menu) const;
    void                   PopulatePanel(PanelWindow& panel) const;
    bool                   Command(Application& app, UINT command);
    std::optional<LRESULT> Message(Application& app, UINT msg, WPARAM w, LPARAM l);
    bool                   Busy() const;
    bool                   CanReconfigure(const Application& app) const;
    void                   PrepareStop(Application& app);
    void                   Shutdown(Application& app);
};
