#pragma once
#include "../common/Win32.h"
#include "../common/NativeHandles.h"
#include "../common/PluginApi.h"
#include "../config/PortableIni.h"
#include <map>

struct Application;
inline constexpr UINT TrayIconToggle = 3200;

class DynamicPlugins {
    struct Module {
        std::wstring                                name;
        UINT                                        command{};
        NativeHandles::Unique<HMODULE, FreeLibrary> library;
        const TG_PluginV1*                          api{};

        std::wstring Key() const;
        bool         Load(Application& app);
        void         Unload();
        ~Module() { Unload(); }
    };
    std::map<std::wstring, Module> modules;
    UINT                           nextCommand = TrayIconToggle + 1;
    bool                           dispatching{};
    bool                           initialized{};

  public:
    void Scan(const std::wstring& root);
    void Configure(Application& app, const PortableIni::SectionRows& switches);
    void AppendSwitches(HMENU menu) const;
    bool Command(Application& app, UINT command);
    void Notify(UINT event, WPARAM w = 0, LPARAM l = 0);
    bool TrayActive() const;
    bool Dispatching() const { return dispatching; }
    void Shutdown();
};
