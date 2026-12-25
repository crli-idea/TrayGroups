#include "DynamicPlugins.h"
#include "../common/AppVersion.h"
#include "../common/DebugLog.h"
#include "Application.h"
#include <set>

namespace {
using namespace TraySupport;
std::wstring Directory(const std::wstring& root) {
    return root + L"\\plugins";
}

// The updater also distributes the EXE alone. Bootstrap only a new directory,
// so removing a DLL from an existing installation is respected.
void Bootstrap(const std::wstring& root) {
    auto                     dir = Directory(root);
    constexpr const wchar_t* names[]{L"TrayIcon", L"Groups", L"Capture", L"Resources", L"Wallpaper", L"Sshfs", L"Update"};
    if (!FindResourceW(nullptr, MAKEINTRESOURCEW(302), RT_RCDATA) || GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES)
        return;
    const auto staging = dir + L".new." + std::to_wstring(GetCurrentProcessId());
    if (!CreateDirectoryW(staging.c_str(), nullptr))
        return;
    size_t count = 0;
    for (auto name : names) {
        auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(302 + count), RT_RCDATA);
        if (!resource)
            break;
        auto        bytes = LockResource(LoadResource(nullptr, resource));
        auto        size  = SizeofResource(nullptr, resource);
        auto        path  = staging + L"\\" + name + L".dll";
        PendingFile file;
        if (!bytes || !size || !file.Write(path, bytes, size) || !file.Commit(path, false))
            break;
        ++count;
    }
    if (count == std::size(names) && MoveFileW(staging.c_str(), dir.c_str()))
        return;
    for (size_t i = 0; i < count; ++i)
        DeleteFileW((staging + L"\\" + names[i] + L".dll").c_str());
    RemoveDirectoryW(staging.c_str());
    DebugLog::Write(L"PLUGIN failed to initialize plugins directory");
}

void WINAPI Log(LPCWSTR message) {
    if (message)
        DebugLog::Write(message);
}
} // namespace

std::wstring DynamicPlugins::Module::Key() const {
    return command == TrayIconToggle ? L"TrayIcon" : L"DLL." + name;
}

bool DynamicPlugins::Module::Load(Application& app) {
    const auto                                  path = Directory(app.tray.root) + L"\\" + name + L".dll";
    NativeHandles::Unique<HMODULE, FreeLibrary> dll(
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!dll) {
        app.tray.LogError(L"无法加载插件 " + path + L" Win32=" + std::to_wstring(GetLastError()));
        return false;
    }
    auto query  = reinterpret_cast<TG_QueryPlugin>(GetProcAddress(dll, "TrayGroupsPluginV1"));
    auto plugin = query ? query() : nullptr;
    if (!plugin || plugin->size < sizeof(TG_PluginV1) || plugin->abi != TG_ABI_V1 || !plugin->start || !plugin->stop) {
        app.tray.LogError(L"插件接口不兼容 " + path);
        return false;
    }
    const TG_HostV1 host{sizeof(TG_HostV1), TG_ABI_V1, app.window, app.icon, TRAYGROUPS_VERSION_W, TrayCallback, TrayActionMessage, Log};
    if (!plugin->start(&host)) {
        app.tray.LogError(L"插件启动失败 " + path);
        return false;
    }
    library = std::move(dll);
    api     = plugin;
    DebugLog::Write(L"PLUGIN loaded " + name);
    return true;
}

void DynamicPlugins::Module::Unload() {
    if (auto current = std::exchange(api, nullptr)) {
        current->stop();
        library.Reset();
        DebugLog::Write(L"PLUGIN unloaded " + name);
    }
}

bool DynamicPlugins::TrayActive() const {
    auto tray = modules.find(L"trayicon");
    return tray != modules.end() && tray->second.api;
}

void DynamicPlugins::Scan(const std::wstring& root) {
    if (dispatching)
        return;
    std::set<std::wstring>                   present;
    WIN32_FIND_DATAW                         file{};
    NativeHandles::Unique<HANDLE, FindClose> search(FindFirstFileW((Directory(root) + L"\\*.dll").c_str(), &file));
    if (search) {
        do {
            if (file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
                continue;
            std::wstring name(file.cFileName);
            if (name.size() <= 4 || Lower(name.substr(name.size() - 4)) != L".dll")
                continue;
            name.resize(name.size() - 4);
            if (name.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != name.npos)
                continue;
            auto key = Lower(name);
            if (Plugins::Reserved(key))
                continue;
            present.insert(key);
            if (modules.contains(key) || nextCommand > 0xffff)
                continue;
            auto& item   = modules[key];
            item.name    = name;
            item.command = key == L"trayicon" ? TrayIconToggle : nextCommand++;
        } while (FindNextFileW(search, &file));
    }
    // Never reuse command IDs after a rescan while a popup is open.
    std::erase_if(modules, [&](const auto& entry) { return !entry.second.api && !present.contains(entry.first); });
}

void DynamicPlugins::Configure(Application& app, const std::wstring& text) {
    if (dispatching)
        return;
    if (!initialized) {
        Bootstrap(app.tray.root);
        initialized = true;
    }
    Scan(app.tray.root);
    dispatching = true;
    auto fields = PortableIni::Section(text, L"[plugins]");
    for (auto& [key, item] : modules) {
        auto setting = fields.find(Lower(item.Key()));
        bool on      = setting == fields.end() ? item.command == TrayIconToggle : setting->second == L"1";
        if (on && !item.api)
            item.Load(app);
        if (!on)
            item.Unload();
    }
    dispatching = false;
}

void DynamicPlugins::AppendSwitches(HMENU menu) const {
    for (const auto& [key, item] : modules) {
        auto label = item.command == TrayIconToggle ? L"T 托盘图标" : item.name + L".dll";
        AppendMenuW(menu, MF_STRING | (item.api ? MF_CHECKED : 0), item.command, label.c_str());
    }
}

bool DynamicPlugins::Command(Application& app, UINT command) {
    if (dispatching || command < TrayIconToggle)
        return false;
    auto it = std::ranges::find_if(modules, [&](const auto& entry) { return entry.second.command == command; });
    if (it == modules.end())
        return false;
    auto&                    item   = it->second;
    bool                     enable = !item.api;
    PortableIni::Transaction change(app.tray.ini);
    Plugins::SetSwitch(change.text, item.Key(), enable);
    std::wstring error;
    dispatching = true;
    if (enable && !item.Load(app)) {
        error = app.tray.lastError;
    } else if (!change.Save(error)) {
        if (enable)
            item.Unload();
    } else if (!enable) {
        item.Unload();
    }
    dispatching = false;
    if (!error.empty())
        MessageBoxW(app.sheet.window ? app.sheet.window : app.window, error.c_str(), L"插件", MB_ICONERROR);
    return true;
}

void DynamicPlugins::Notify(UINT event, WPARAM w, LPARAM l) {
    if (dispatching)
        return;
    dispatching = true;
    for (auto& [key, item] : modules)
        if (item.api && item.api->notify)
            item.api->notify(event, w, l);
    dispatching = false;
}

void DynamicPlugins::Shutdown() {
    dispatching = true;
    modules.clear();
    dispatching = false;
}
