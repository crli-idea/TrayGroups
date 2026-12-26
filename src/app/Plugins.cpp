#include "../common/Win32.h"

#include "../common/AppVersion.h"
#include "../common/DebugLog.h"
#include "Application.h"
#include <ranges>
#include <set>

namespace {
using namespace TraySupport;
std::wstring Directory(const std::wstring& root) {
    return root + L"\\plugins";
}

bool Extract(UINT id, const std::wstring& path, PendingFile& file) {
    auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!resource)
        return false;
    auto bytes = LockResource(LoadResource(nullptr, resource));
    auto size  = SizeofResource(nullptr, resource);
    return bytes && size && file.Write(path, bytes, size);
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
        auto        path = staging + L"\\" + name + L".dll";
        PendingFile file;
        if (!Extract(302 + count, path, file) || !file.Commit(path, false))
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

#ifdef NATIVE_TEST_BUILD
extern const Plugin        GroupsPlugin, ResourcesPlugin, CapturePlugin, WallpaperPlugin, SshfsPlugin, UpdatePlugin;
static const Plugin* const testPlugins[]{&GroupsPlugin, &ResourcesPlugin, &CapturePlugin, &WallpaperPlugin, &SshfsPlugin, &UpdatePlugin};
#endif
Plugins::Plugins() {
#ifdef NATIVE_TEST_BUILD
    for (auto& item : builtins)
        if (item.Id() != PluginId::Sshfs)
            enabled.items[item.Index()] = item.feature = testPlugins[item.Index()];
#endif
}

// 两种接口只在解析导出函数时分流。配置校验失败时，调用方负责撤销新加载的 DLL。
std::wstring Plugins::Module::Open(Application& app, const std::wstring& file) {
#ifdef NATIVE_TEST_BUILD
    if (!External()) {
        feature = testPlugins[Index()];
        return {};
    }
#endif
    auto                                        name = key.starts_with(L"DLL.") ? key.substr(4) : key;
    auto                                        path = file.empty() ? Directory(app.tray.root) + L"\\" + name + L".dll" : file;
    NativeHandles::Unique<HMODULE, FreeLibrary> dll(
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!dll)
        return L"无法加载插件 " + path + L" Win32=" + std::to_wstring(GetLastError());
    if (External()) {
        auto query = reinterpret_cast<TG_QueryPlugin>(GetProcAddress(dll, "TrayGroupsPluginV1"));
        auto api   = query ? query() : nullptr;
        if (!api || api->size < sizeof(TG_PluginV1) || api->abi != TG_ABI_V1 || !api->start || !api->stop)
            return L"插件接口不兼容 " + path;
        extension = api;
    } else {
        using Query = const Plugin*(WINAPI*)(DWORD, size_t, size_t, void (*)(const std::wstring&));
        auto query  = reinterpret_cast<Query>(GetProcAddress(dll, "TrayGroupsFeatureV5"));
        auto api    = query ? query(__GNUC__ * 100 + __GNUC_MINOR__, sizeof(FeatureHost), sizeof(Plugin), DebugLog::Write) : nullptr;
        if (!api || api->id != Id() || (Id() == PluginId::Capture && !api->capture) || (Id() == PluginId::Wallpaper && !api->wallpaper) ||
            (Id() == PluginId::Groups && !api->groups))
            return L"插件接口不兼容 " + path;
        feature = api;
    }
    library = std::move(dll);
    DebugLog::Write(L"PLUGIN loaded " + path);
    return {};
}

std::wstring Plugins::Module::Load(Application& app, const Config::Node& options) {
    auto error = Loaded() ? std::wstring{} : Open(app);
    if (feature && feature->validate)
        if (auto reason = feature->validate(options))
            return reason;
    // 外部 start 可拒绝启用；开关提交失败时由 Unload 配对清理。
    if (extension && state != State::Running) {
        const TG_HostV1 host{sizeof(TG_HostV1), TG_ABI_V1, app.window, app.icon, TRAYGROUPS_VERSION_W, TrayCallback, TrayActionMessage, Log};
        if (!extension->start(&host))
            return L"插件启动失败 " + key;
        Activate(app, {});
    }
    return error;
}

// 打开 DLL 和运行插件是两件事。只读命令、看护和校验失败的模块都不走启停回调。
void Plugins::Module::Activate(Application& app, const Config::Node& options) {
    bool running = state == State::Running;
    if (feature) {
        if (auto hook = running ? feature->reload : feature->start)
            hook(app, options);
        if (feature->groups && (running || app.tray.recovery.Complete()))
            feature->groups->refresh(app.tray, running && !app.tray.rules.config.foldIcons);
    } else if (running && extension->notify)
        extension->notify(TG_EVENT_RELOAD, 0, 0);
    state = State::Running;
    DebugLog::Write((running ? L"PLUGIN reload " : L"PLUGIN start ") + key);
}

void Plugins::Module::PrepareStop() {
    if (state != State::Running)
        return;
    state = State::Stopping;
    if (feature && feature->prepareStop)
        feature->prepareStop();
}
void Plugins::Module::Unload(bool failed) {
    PrepareStop();
    if (state == State::Stopping) {
        if (extension)
            extension->stop();
        else if (feature->stop)
            feature->stop();
        DebugLog::Write(L"PLUGIN stop " + key);
    }
    state     = failed ? State::Failed : State::Off;
    extension = nullptr;
    feature   = nullptr;
    library.Reset();
}

std::optional<int> Plugins::Helper(Application& app, const std::wstring& args) {
    if (!args.starts_with(L"--sshfs-"))
        return {};
    auto         item = std::ranges::find(builtins, ToggleId(PluginId::Sshfs), &Module::command);
    Config::Node profile;
    if (item == std::end(builtins) || !Config::Read(app.tray.profilePath, profile) || !profile.Plugin(L"sshfs").Flag(L"enabled") ||
        !item->Load(app, profile.Plugin(L"sshfs")).empty())
        return ERROR_INVALID_PARAMETER;
    return item->feature->helper ? item->feature->helper(args, profile.Plugin(L"sshfs")) : ERROR_PROC_NOT_FOUND;
}

// 禁用或移除插件后仍可恢复。看护用私有副本，等待期间不会锁住可热替换的 Groups.dll。
// 临时文件的生命周期覆盖 DLL，退出前先释放 DLL，再删除文件。
int Plugins::RunGroups(Application& app, const std::wstring& command, HWND existing) {
    Call  guard(*this);
    auto& tray    = app.tray;
    bool  restore = command.empty() || command == L"--restore";
    if (restore && tray.recovery.records.empty() && GetFileAttributesW(tray.recovery.path.c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetLastError() == ERROR_FILE_NOT_FOUND) {
        tray.recovery.healthy = true;
        return 0;
    }
    PendingFile file;
    Module      helper{L"Groups", L"", ToggleId(PluginId::Groups)};
    auto        api = enabled.Groups();
    if (!api) {
        if (command.starts_with(L"--recovery-watch ") || !helper.Open(app).empty()) {
            wchar_t temp[MAX_PATH + 1]{};
            auto    n = GetTempPathW(std::size(temp), temp);
            if (!n || n >= std::size(temp) || !Extract(303, std::wstring(temp) + L"TrayGroups.Groups", file) ||
                !helper.Open(app, file.Path()).empty()) {
                tray.recovery.healthy = false;
                app.LogError(L"无法加载分组插件或内嵌恢复副本");
                return 2;
            }
        }
        api = helper.feature->groups;
    }
    if (restore)
        return api->restore(tray, !command.empty()) ? 0 : 1;
    return api->command(tray, command, existing);
}

bool Plugins::TrayActive() const {
    auto tray = extensions.find(L"trayicon");
    return tray != extensions.end() && tray->second.state == State::Running;
}

void Plugins::Scan(const std::wstring& root) {
    if (InCallback())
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
            auto key = Lower(name);
            if (name.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != name.npos ||
                std::ranges::any_of(builtins, [&](const auto& item) { return Lower(item.key) == key; }))
                continue;
            present.insert(key);
            if (extensions.contains(key) || nextCommand > 0xffff)
                continue;
            extensions.emplace(key, key == L"trayicon" ? Module{L"TrayIcon", L"T 托盘图标", TrayIconToggle}
                                                       : Module{L"DLL." + name, name + L".dll", nextCommand++});
        } while (FindNextFileW(search, &file));
    }
    // 旧弹出菜单可能仍持有命令号，重新发现的扩展使用新编号。
    std::erase_if(extensions, [&](const auto& entry) { return !entry.second.Loaded() && !present.contains(entry.first); });
}

void Plugins::Configure(Application& app, const Config::Node& profile, bool reload) {
    if (InCallback())
        return;
    if (!initialized)
        Bootstrap(app.tray.root);
    Scan(app.tray.root);
    Call      guard(*this);
    PluginSet next;
    auto      load = [&](Module& item) {
        const auto& options   = profile.Plugin(Lower(item.key));
        const bool  running   = item.state == State::Running;
        bool        requested = item.Requested(options);
        auto        error     = requested ? item.Load(app, options) : std::wstring{};
        if (!error.empty())
            app.LogError(error);
        if (!requested || !error.empty()) {
            // 正在运行的内置插件要等借用接口的窗口关闭后再停。
            if (item.External() || !running)
                item.Unload(!error.empty());
        } else if (item.feature)
            next.items[item.Index()] = item.feature;
        else if (running && reload)
            item.Activate(app, options);
    };
    for (auto& [key, item] : extensions)
        load(item);
    for (auto& item : builtins)
        load(item);
    Publish(app, next, profile, reload);
}

void Plugins::Publish(Application& app, PluginSet next, const Config::Node& profile, bool reload) {
    // 先销毁借用了旧接口的窗口，再停止插件，最后释放 DLL。
    bool reopen = next != enabled && app.sheet.window;
    if (next != enabled) {
        app.panel.Close();
        if (reopen)
            DestroyWindow(app.sheet.window);
    }
    if (initialized && enabled.Groups() && !next.Groups() && app.Running())
        app.DisableGroups();
    enabled = next;
    for (auto& item : builtins) {
        const auto& options = profile.Plugin(Lower(item.key));
        if (enabled.Has(item.Id())) {
            if (reload || item.state != State::Running)
                item.Activate(app, options);
        } else if (item.Loaded())
            item.Unload(item.Requested(options));
    }
    initialized = true;
    if (reopen)
        app.ShowSettings();
}

void Plugins::AppendToMenu(HMENU menu) const {
    for (auto& item : builtins) {
        if (!enabled.Has(item.Id()))
            continue;
        if (item.feature->menu)
            item.feature->menu(menu);
        else
            for (auto& action : item.feature->actions)
                AppendMenuW(menu, MF_STRING, action.id, action.title);
    }
    if (!TrayActive() && enabled.Groups())
        AppendMenuW(menu, MF_STRING, OpenPanelCommand, L"打开分组面板");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    NativeHandles::Unique<HMENU, DestroyMenu> switches(CreatePopupMenu());
    if (!switches)
        return;
    auto append = [&](const Module& item) {
        auto label = item.title + (item.state == State::Failed ? L"（加载失败）" : L"");
        AppendMenuW(switches, MF_STRING | (item.state == State::Running ? MF_CHECKED : 0), item.command, label.c_str());
    };
    for (auto& [key, item] : extensions)
        append(item);
    for (auto& item : builtins)
        append(item);
    if (AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(static_cast<HMENU>(switches)), L"插件"))
        switches.Release();
}

void Plugins::PopulatePanel(PanelWindow& panel) const {
    panel.buttons.clear();
    auto capture = enabled.Capture();
    panel.status = capture ? capture->status : nullptr;
    if (!panel.status)
        return;
    for (auto& item : builtins) {
        if (!enabled.Has(item.Id()))
            continue;
        for (auto& action : item.feature->actions)
            if (action.button)
                panel.buttons.emplace_back(action.id, action.button);
    }
}

void Plugins::Toggle(Application& app, Module& item) {
    if (InCallback() || !app.Running())
        return;
    HWND owner = app.sheet.window ? app.sheet.window : app.window;
    if (!item.External() && !CanReconfigure(app)) {
        MessageBoxW(owner, L"请先完成截图或更新任务，并应用或取消正在编辑的设置。", L"插件", MB_ICONINFORMATION);
        return;
    }
    Call                guard(*this);
    Config::Transaction change(app.tray.profilePath);
    bool                on = !item.Loaded();
    change.root[L"plugins"][Lower(item.key)].FlagTo(L"enabled", on);
    auto error = on ? item.Load(app, change.root.Plugin(Lower(item.key))) : std::wstring{};
    if (!error.empty() || !change.Save(error)) {
        if (on)
            item.Unload(true);
        MessageBoxW(owner, error.c_str(), item.title.c_str(), MB_ICONERROR);
        return;
    }
    // 单个开关不重载其他插件，也不把磁盘上尚未重载的改动带入本次操作。
    if (item.External()) {
        if (!on)
            item.Unload();
        return;
    }
    auto next                = enabled;
    next.items[item.Index()] = on ? item.feature : nullptr;
    Publish(app, next, change.root, false);
}

void Plugins::Command(Application& app, UINT command) {
    if (command >= TrayIconToggle) {
        for (auto& [key, item] : extensions)
            if (item.command == command)
                return Toggle(app, item);
    } else if (command >= PluginToggleBase) {
        for (auto& item : builtins)
            if (item.command == command)
                return Toggle(app, item);
    } else {
        Call guard(*this);
        for (auto item : enabled.items) {
            if (!item)
                continue;
            auto action = std::ranges::find(item->actions, command, &MenuAction::id);
            if (action != item->actions.end())
                return action->run(app);
        }
    }
}

void Plugins::Notify(UINT event, WPARAM w, LPARAM l) {
    if (InCallback())
        return;
    Call guard(*this);
    for (auto& [key, item] : extensions)
        if (item.state == State::Running && item.extension->notify)
            item.extension->notify(event, w, l);
}
std::optional<LRESULT> Plugins::Message(Application& app, UINT msg, WPARAM w, LPARAM l) {
    Call guard(*this);
    for (auto item : enabled.items)
        if (item && item->message)
            if (auto result = item->message(app, msg, w, l))
                return result;
    return {};
}
bool Plugins::Busy() const {
    return std::ranges::any_of(enabled.items, [](auto p) { return p && p->busy && p->busy(); });
}
bool Plugins::CanReconfigure(const Application& app) const {
    if (InCallback() || Busy() || app.sheet.HasChanges() || (app.sheet.window && !IsWindowEnabled(app.sheet.window)))
        return false;
    return std::ranges::none_of(enabled.items, [](auto p) { return p && p->preventUnload && p->preventUnload(); });
}
void Plugins::PrepareStop() {
    Call guard(*this);
    for (auto& item : std::views::reverse(builtins))
        item.PrepareStop();
    for (auto& [key, item] : std::views::reverse(extensions))
        item.PrepareStop();
}
void Plugins::Shutdown() {
    Call guard(*this);
    for (auto& item : std::views::reverse(builtins)) {
        enabled.items[item.Index()] = nullptr;
        item.Unload();
    }
    for (auto& [key, item] : std::views::reverse(extensions))
        item.Unload();
    initialized = false;
}
