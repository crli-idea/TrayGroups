#include "../common/Win32.h"

#include "../common/AppVersion.h"
#include "../common/Bundle.h"
#include "../common/DebugLog.h"
#include "Application.h"
#include <ranges>
#include <set>

namespace {
using namespace TraySupport;
std::wstring Directory(const std::wstring& root) {
    return root + L"\\plugins";
}

void WINAPI Log(LPCWSTR message) {
    if (message)
        DebugLog::Write(message);
}
} // namespace

#ifndef NATIVE_TEST_BUILD
Plugins::Plugins() = default;
#endif

Plugins::Module* Plugins::Lookup(const std::wstring& id) {
    for (auto& m : modules)
        if (m.spec.id == id)
            return &m;
    return nullptr;
}
UINT Plugins::CommandId(std::wstring_view id) const {
    for (auto& m : modules)
        if (m.spec.id == id)
            return m.command;
    return 0;
}
int Plugins::Status(const std::wstring& id) const {
    for (auto& m : modules)
        if (m.spec.id == id)
            return m.process && !m.Alive() ? 3 : m.state == State::Running ? 2 : m.state == State::Failed ? 3 : 1;
    return 0;
}

std::wstring Plugins::Module::Open(const std::wstring& path) {
#ifdef NATIVE_TEST_BUILD
    if (linked) {
        feature = linked;
        return {};
    }
#endif
    NativeHandles::Unique<HMODULE, FreeLibrary> dll(
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!dll)
        return L"无法加载插件 " + path + L" Win32=" + std::to_wstring(GetLastError());
    auto query      = reinterpret_cast<TG_QueryPlugin>(GetProcAddress(dll, "TrayGroupsPluginV3"));
    auto descriptor = query ? query() : nullptr;
    if (!descriptor || descriptor->size < sizeof(TG_PluginV3) || descriptor->abi != TG_ABI_V3 || !descriptor->id || !descriptor->version ||
        spec.id != descriptor->id || spec.version != descriptor->version)
        return L"插件身份或接口不兼容 " + path;
    if (spec.desktop) {
        auto api = descriptor->native
                       ? static_cast<const Plugin*>(descriptor->native(__GNUC__ * 100 + __GNUC_MINOR__, sizeof(FeatureHost), sizeof(Plugin), Log))
                       : nullptr;
        if (!api || !api->id || spec.id != api->id)
            return L"桌面接口不兼容 " + path;
        feature = api;
    } else {
        if (descriptor->native || !descriptor->start || !descriptor->stop || (!spec.commands.empty() && !descriptor->invoke) ||
            (!spec.fields.empty() && !descriptor->reload))
            return L"插件缺少回调 " + path;
        extension = descriptor;
    }
    library = std::move(dll);
    DebugLog::Write(L"PLUGIN loaded " + path);
    return {};
}

std::wstring Plugins::Module::Load(Application& app, const Config::Node& options) {
    Config::Node next;
    if (!spec.Values(options, next))
        return L"插件配置无效 " + spec.id;
    if (spec.isolated) {
        values = std::move(next);
        if (!Loaded()) {
            if (!spec.available || !StartWorker(app))
                return L"插件进程启动失败 " + spec.id;
            Activate(app, {});
        }
        return {};
    }
    if (!Loaded()) {
        if (!spec.available)
            return L"插件文件缺失 " + spec.id;
        if (auto error = Open(spec.path); !error.empty())
            return error;
    }
    values = std::move(next);
    if (feature && feature->validate)
        if (auto reason = feature->validate(options))
            return reason;
    // 外部 start 可拒绝启用；开关提交失败时由 Unload 配对清理。
    if (extension && state != State::Running) {
        const TG_HostV3 host{sizeof(TG_HostV3), TG_ABI_V3, app.window, app.icon, TRAYGROUPS_VERSION_W, TrayCallback, TrayActionMessage, Log};
        auto            fields = spec.Options(values);
        if (!extension->start(&host, fields.data(), (UINT)fields.size()))
            return L"插件启动失败 " + spec.id;
        Activate(app, {});
    }
    return {};
}

// 打开 DLL 和运行插件是两件事。只读命令、看护和校验失败的模块都不走启停回调。
void Plugins::Module::Activate(Application& app, const Config::Node& options) {
    bool running = state == State::Running;
    if (feature) {
        if (auto hook = running ? feature->reload : feature->start)
            hook(app, options);
        if (feature->groups && (running || app.tray.recovery.Complete()))
            feature->groups->refresh(app.tray, running && !app.tray.rules.config.foldIcons);
    } else if (running && process) {
        if (!Send(parent, {})) {
            Unload(true);
            return;
        }
    } else if (running) {
        if (extension->reload) {
            auto fields = spec.Options(values);
            extension->reload(fields.data(), (UINT)fields.size());
        } else if (extension->notify)
            extension->notify(TG_EVENT_RELOAD, 0, 0);
    }
    state = State::Running;
    DebugLog::Write((running ? L"PLUGIN reload " : L"PLUGIN start ") + spec.id);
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
    StopWorker();
    if (state == State::Stopping) {
        if (extension)
            extension->stop();
        else if (feature && feature->stop)
            feature->stop();
        DebugLog::Write(L"PLUGIN stop " + spec.id);
    }
    state     = failed ? State::Failed : State::Off;
    extension = nullptr;
    feature   = nullptr;
    library.Reset();
}

std::optional<int> Plugins::Helper(Application& app, const std::wstring& args) {
    if (!args.starts_with(L"--"))
        return {};
    auto separator = args.find(L'-', 2);
    if (separator == args.npos)
        return {};
    auto key = args.substr(2, separator - 2);
    if (!Bundle::Identifier(key))
        return {};
    Scan(app.tray.root);
    auto item = Lookup(key);
    if (!item || !item->spec.helper || !item->spec.desktop)
        return {};
    Config::Node profile;
    if (!Config::Read(app.tray.profilePath, profile) || !item->Requested(profile.Plugin(key)) || !item->Load(app, profile.Plugin(key)).empty())
        return ERROR_INVALID_PARAMETER;
    return item->feature->helper ? item->feature->helper(args, profile.Plugin(key)) : ERROR_PROC_NOT_FOUND;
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
    Module      helper;
    helper.spec.id      = L"groups";
    helper.spec.desktop = true;
    helper.spec.version = TRAYGROUPS_VERSION_W;
#ifdef NATIVE_TEST_BUILD
    if (auto item = Lookup(helper.spec.id))
        helper.linked = item->linked;
#endif
    auto api = enabled.Groups();
    if (!api) {
        if (command.starts_with(L"--recovery-watch ") || !helper.Open(Directory(tray.root) + L"\\groups\\groups.dll").empty()) {
            wchar_t temp[MAX_PATH + 1]{};
            auto    n        = GetTempPathW(std::size(temp), temp);
            auto    catalog  = Bundle::Catalog(nullptr);
            auto    recovery = std::ranges::find(catalog, helper.spec.id, &Bundle::Package::id);
            if (!n || n >= std::size(temp) || recovery == catalog.end() ||
                !Bundle::Extract(nullptr, recovery->resource, std::wstring(temp) + L"TrayGroups.Groups", file) || !helper.Open(file.Path()).empty()) {
                tray.recovery.healthy = false;
                app.LogError(L"无法加载分组插件或内嵌恢复副本");
                return 2;
            }
        }
        api = helper.feature->groups;
    }
    if (!api) {
        tray.recovery.healthy = false;
        return 2;
    }
    if (restore)
        return api->restore(tray, !command.empty()) ? 0 : 1;
    return api->command(tray, command, existing);
}

bool Plugins::TrayActive() const {
    return Status(L"trayicon") == 2;
}

// Keep a loaded module's descriptor until stop. Never recycle an old menu ID.
void Plugins::Scan(const std::wstring& root) {
    if (InCallback() || editing)
        return;
    std::set<std::wstring> present;
    auto                   scan = [&](const std::wstring& id, bool project) {
        if (!Extensions::Identifier(id) || id == L"panel" || !present.insert(id).second)
            return;
        auto existing = Lookup(id);
        if (existing && existing->process && !existing->Alive())
            existing->Unload(true);
        if (existing && existing->Loaded())
            return;
        auto                 folder = Directory(root) + L"\\" + id;
        auto                 attr   = GetFileAttributesW(folder.c_str());
        Extensions::Manifest spec;
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT) || !spec.Read(folder, id, project)) {
            if (!project) {
                present.erase(id);
                return;
            }
            spec    = {};
            spec.id = spec.title = id;
        }
        if (existing && existing->spec.source == spec.source) {
            existing->spec.available = spec.available;
            return;
        }
        if (nextCommand + spec.commands.size() + 2 > 0xffff)
            return;
        Module m;
        m.command = nextCommand++;
        if (!spec.fields.empty())
            spec.edit = nextCommand++;
        for (auto& action : spec.commands)
            action.menu = nextCommand++;
        m.spec = std::move(spec);
        if (existing)
            *existing = std::move(m);
        else
            modules.push_back(std::move(m));
    };
    for (auto& entry : Bundle::Catalog(nullptr))
        scan(entry.id, true);
    WIN32_FIND_DATAW                         file{};
    NativeHandles::Unique<HANDLE, FindClose> search(FindFirstFileW((Directory(root) + L"\\*").c_str(), &file));
    if (search)
        do {
            if (file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                scan(Lower(file.cFileName), false);
        } while (FindNextFileW(search, &file));
    std::erase_if(modules, [&](const auto& item) { return !item.Loaded() && !present.contains(item.spec.id); });
}

void Plugins::Configure(Application& app, const Config::Node& profile, bool reload) {
    if (InCallback() || editing)
        return;
    Scan(app.tray.root);
    Call      guard(*this);
    PluginSet next;
    auto      load = [&](Module& item) {
        const auto& options   = profile.Plugin(item.spec.id);
        const bool  running   = item.state == State::Running;
        bool        requested = item.Requested(options);
        auto        error     = requested ? item.Load(app, options) : std::wstring{};
        if (!error.empty())
            app.LogError(error);
        if (!requested || !error.empty()) {
            // 正在运行的内置插件要等借用接口的窗口关闭后再停。
            if (!item.spec.desktop || !running)
                item.Unload(!error.empty());
        } else if (item.feature)
            next.items.push_back(item.feature);
        else if (running && reload)
            item.Activate(app, options);
    };
    for (auto& item : modules)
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
    for (auto& item : modules) {
        const auto& options = profile.Plugin(item.spec.id);
        if (!item.feature)
            continue;
        if (enabled.Has(item.spec.id)) {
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
    for (auto feature : enabled.items) {
        if (feature->menu)
            feature->menu(menu);
        else
            for (auto& action : feature->actions)
                AppendMenuW(menu, MF_STRING, action.id, action.title);
    }
    for (auto& item : modules) {
        auto& spec = item.spec;
        if (!spec.edit && spec.commands.empty())
            continue;
        NativeHandles::Unique<HMENU, DestroyMenu> sub(CreatePopupMenu());
        if (!sub)
            continue;
        if (spec.edit)
            AppendMenuW(sub, MF_STRING, spec.edit, L"设置…");
        if (item.state == State::Running)
            for (auto& action : spec.commands)
                AppendMenuW(sub, MF_STRING, action.menu, action.title.c_str());
        if (GetMenuItemCount(sub) > 0 && AppendMenuW(menu, MF_POPUP, (UINT_PTR)(HMENU)sub, item.spec.title.c_str()))
            sub.Release();
    }
    if (!TrayActive() && enabled.Groups())
        AppendMenuW(menu, MF_STRING, OpenPanelCommand, L"打开分组面板");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    NativeHandles::Unique<HMENU, DestroyMenu> switches(CreatePopupMenu());
    if (!switches)
        return;
    auto append = [&](const Module& item) {
        auto label = item.spec.title + (item.state == State::Failed ? L"（加载失败）" : L"");
        AppendMenuW(switches, MF_STRING | (item.state == State::Running ? MF_CHECKED : 0), item.command, label.c_str());
    };
    for (auto& item : modules)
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
    for (auto feature : enabled.items)
        for (auto& action : feature->actions)
            if (action.button)
                panel.buttons.emplace_back(action.id, action.button);
}

bool Plugins::Toggle(Application& app, Module& item, std::optional<bool> requested) {
    if (InCallback() || editing || !app.Running())
        return false;
    HWND owner = app.sheet.window ? app.sheet.window : app.window;
    if (item.spec.desktop && !CanReconfigure(app)) {
        if (!requested)
            MessageBoxW(owner, L"请先完成截图或更新任务，并应用或取消正在编辑的设置。", L"插件", MB_ICONINFORMATION);
        return false;
    }
    Call                guard(*this);
    Config::Transaction change(app.tray.profilePath);
    bool                on = requested.value_or(!item.Loaded());
    if (!change.Valid())
        return false;
    bool same = on == item.Loaded();
    if (same && on == item.Requested(change.root.Plugin(item.spec.id)))
        return true;
    change.root[L"plugins"][item.spec.id].FlagTo(L"enabled", on);
    auto error = on && !same ? item.Load(app, change.root.Plugin(item.spec.id)) : std::wstring{};
    if (!error.empty() || !change.Save(error)) {
        if (on && !same)
            item.Unload(true);
        if (!requested)
            MessageBoxW(owner, error.c_str(), item.spec.title.c_str(), MB_ICONERROR);
        return false;
    }
    if (same) {
        if (!on)
            item.state = State::Off;
        return true;
    }
    // 单个开关不重载其他插件，也不把磁盘上尚未重载的改动带入本次操作。
    if (!item.spec.desktop) {
        if (!on)
            item.Unload();
        return true;
    }
    PluginSet next;
    for (auto& current : modules)
        if (current.feature && (&current != &item || on))
            next.items.push_back(current.feature);
    Publish(app, next, change.root, false);
    return true;
}

void Plugins::Command(Application& app, UINT command) {
    if (command >= PluginToggleBase) {
        for (auto& item : modules) {
            auto& spec = item.spec;
            if (item.command == command) {
                Toggle(app, item);
                return;
            }
            if (spec.edit == command)
                return Editor(app, spec);
            for (auto& action : spec.commands)
                if (action.menu == command) {
                    if (!Invoke(spec.id, action.key))
                        app.LogError(L"插件命令执行失败：" + spec.id + L"." + action.key);
                    return;
                }
        }
        return;
    }
    Call guard(*this);
    for (auto item : enabled.items) {
        auto action = std::ranges::find(item->actions, command, &MenuAction::id);
        if (action != item->actions.end())
            return action->run(app);
    }
}

void Plugins::Notify(UINT event, WPARAM w, LPARAM l) {
    if (InCallback())
        return;
    Call guard(*this);
    for (auto& item : modules) {
        if (item.state != State::Running)
            continue;
        if (item.process) {
            if (item.Alive())
                PostMessageW(item.channel, Module::EventBase + event, w, l);
            else
                item.Unload(true);
        } else if (item.extension && item.extension->notify)
            item.extension->notify(event, w, l);
    }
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
    if (editing || InCallback() || Busy() || app.sheet.HasChanges() || (app.sheet.window && !IsWindowEnabled(app.sheet.window)))
        return false;
    return std::ranges::none_of(enabled.items, [](auto p) { return p && p->preventUnload && p->preventUnload(); });
}
void Plugins::PrepareStop() {
    Call guard(*this);
    for (auto& item : std::views::reverse(modules))
        item.PrepareStop();
}
void Plugins::Shutdown() {
    Call guard(*this);
    enabled.items.clear();
    for (auto& item : std::views::reverse(modules))
        item.Unload();
    initialized = false;
}
