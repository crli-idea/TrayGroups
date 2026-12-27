#pragma once
#include "../common/Win32.h"

#include "../common/PluginApi.h"
#include "../common/tg/win32/NativeHandles.h"
#include "FeatureApi.h"
#include "Manifest.h"
#include <string_view>

struct Application;
struct PanelWindow;
inline constexpr UINT PluginToggleBase = 3100;

// Borrowed desktop capabilities expire when their owner is unloaded.
struct PluginSet {
    std::vector<const Plugin*> items;
    const Plugin*              Get(std::wstring_view id) const {
        for (auto p : items)
            if (id == p->id)
                return p;
        return nullptr;
    }
    bool                        Has(std::wstring_view id) const { return Get(id) != nullptr; }
    bool                        operator==(const PluginSet&) const = default;
    template <class T> const T* Capability(const T* Plugin::* field) const {
        for (auto p : items)
            if (p->*field)
                return p->*field;
        return nullptr;
    }
    bool Offers(UINT command) const {
        return std::ranges::any_of(items, [&](auto plugin) {
            return std::ranges::find(plugin->actions, command, &MenuAction::id) != plugin->actions.end();
        });
    }
    const CaptureApi*   Capture() const { return Capability(&Plugin::capture); }
    const WallpaperApi* Wallpaper() const { return Capability(&Plugin::wallpaper); }
    const GroupApi*     Groups() const { return Capability(&Plugin::groups); }
};

class Plugins {
    enum class State { Off, Running, Stopping, Failed };
    struct Module {
        Extensions::Manifest                        spec;
        UINT                                        command{};
        NativeHandles::Unique<HMODULE, FreeLibrary> library{};
        const Plugin*                               feature{};
        const TG_PluginV3*                          extension{};
        State                                       state{};
        Config::Node                                values;
        NativeHandles::Handle                       process{};
        HWND                                        channel{}, parent{};
        bool                                        Alive() const { return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT; }
        bool                                        StartWorker(Application& app);
        bool                                        Send(HWND owner, const std::wstring& action);
        void                                        StopWorker();
        static constexpr UINT                       EventBase = WM_APP + 200;
#ifdef NATIVE_TEST_BUILD
        const Plugin* linked{};
#endif
        bool         Loaded() const { return feature || extension || process; }
        bool         Requested(const Config::Node& options) const { return options.Flag(L"enabled", spec.defaultEnabled); }
        std::wstring Open(const std::wstring& path);
        std::wstring Load(Application& app, const Config::Node& options);
        void         Activate(Application& app, const Config::Node& options);
        void         PrepareStop();
        void         Unload(bool failed = false);
    };
    std::vector<Module> modules;
    UINT                nextCommand = PluginToggleBase;
    Module*             Lookup(const std::wstring& id);
    PluginSet           enabled;
    unsigned            calls{};
    bool                initialized{}, editing{};
    void                Editor(Application& app, const Extensions::Manifest& spec);
    void                Publish(Application& app, PluginSet next, const Config::Node& profile, bool reload);
    bool                Toggle(Application& app, Module& item, std::optional<bool> requested = {});

  public:
    inline static constexpr ULONG_PTR StatusRequest = 0x54475331;
    Plugins();
    static int Worker(Application& app, const std::wstring& id);
    UINT       CommandId(std::wstring_view id) const;
    int        Status(const std::wstring& id) const;
    int        RunGroups(Application& app, const std::wstring& command = {}, HWND existing = nullptr);
    bool       InCallback() const { return calls != 0; }
    struct Call {
        Plugins& owner;
        explicit Call(Plugins& plugins) : owner(plugins) { ++owner.calls; }
        ~Call() { --owner.calls; }
    };
    const PluginSet&            Enabled() const { return enabled; }
    std::optional<int>          Helper(Application& app, const std::wstring& args);
    const Extensions::Manifest* Find(const std::wstring& id) const;
    std::wstring                List(const Config::Node& profile, HWND resident) const;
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
