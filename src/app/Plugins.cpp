#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "Application.h"

namespace {
using TraySupport::Lower;
struct Feature {
    PluginId       id;
    const wchar_t* key;
    const wchar_t* title;
    const wchar_t* helperPrefix{};
};
constexpr Feature catalog[]{
    {PluginId::Resources, L"Resources", L"资源占用"},   {PluginId::Capture, L"Capture", L"定时截图"},
    {PluginId::Wallpaper, L"Wallpaper", L"显示器壁纸"}, {PluginId::Sshfs, L"SSHFS", L"SSHFS 自动恢复", L"--sshfs-"},
    {PluginId::Update, L"Update", L"检查更新"},         {PluginId::Groups, L"Groups", L"图标分组与隐藏"},
};
static_assert(std::size(catalog) == PluginCount);
constexpr size_t Index(PluginId id) {
    return static_cast<size_t>(id);
}
} // namespace

bool Plugins::Reserved(const std::wstring& key) {
    return std::ranges::any_of(catalog, [&](const auto& item) { return Lower(item.key) == key; });
}
static PluginSet ReadFeatures(const PortableIni::SectionRows& switches, const PortableIni::SectionRows& legacy) {
    PluginSet result;
    for (auto& item : catalog)
        result.flags[Index(item.id)] = switches.Get(Lower(item.key), item.id == PluginId::Sshfs ? legacy.Get(L"enabled") : L"1") == L"1";
    return result;
}
PluginSet Plugins::Read(const std::wstring& text) {
    auto ini = PortableIni::PluginSections(text);
    return ReadFeatures(ini[L"[plugins]"], ini[L"[sshfs]"]);
}

Plugins::Plugins() {
#ifdef NATIVE_TEST_BUILD
    // Static test doubles share the harness's fake encoder and desktop fixtures.
    enabled = Read(L"");
    for (auto feature : {&GroupsPlugin, &ResourcesPlugin, &CapturePlugin, &WallpaperPlugin, &SshfsPlugin, &UpdatePlugin})
        features[Index(feature->id)] = feature;
#else
    enabled.flags.fill(false);
#endif
}

bool Plugins::Load(PluginId id, const std::wstring& root) {
    auto i = Index(id);
    if (features[i])
        return true;
    auto                                        entry = std::ranges::find(catalog, id, &Feature::id);
    const auto                                  path  = root + L"\\plugins\\" + entry->key + L".dll";
    NativeHandles::Unique<HMODULE, FreeLibrary> dll(
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!dll) {
        DebugLog::Write(L"PLUGIN unavailable " + path + L" win32=" + std::to_wstring(GetLastError()));
        return false;
    }
    using Query  = const Plugin*(WINAPI*)(DWORD, size_t, size_t, void (*)(const std::wstring&));
    auto query   = reinterpret_cast<Query>(GetProcAddress(dll, "TrayGroupsFeatureV2"));
    auto feature = query ? query(__GNUC__ * 100 + __GNUC_MINOR__, sizeof(FeatureHost), sizeof(Plugin), DebugLog::Write) : nullptr;
    if (!feature || feature->id != id || (id == PluginId::Capture && !feature->capture) || (id == PluginId::Wallpaper && !feature->wallpaper) ||
        (id == PluginId::Groups && !feature->groups)) {
        DebugLog::Write(L"PLUGIN incompatible " + path);
        return false;
    }
    features[i]  = feature;
    libraries[i] = std::move(dll);
    DebugLog::Write(L"PLUGIN loaded " + path);
    return true;
}

void Plugins::Unload(PluginId id) {
    auto i = Index(id);
    if (libraries[i]) {
        DebugLog::Write(std::wstring(L"PLUGIN unloaded ") + std::ranges::find(catalog, id, &Feature::id)->key);
        features[i] = nullptr;
        libraries[i].Reset();
    }
}

SettingsApis Plugins::Apis() const {
    SettingsApis result;
    if (Has(PluginId::Capture))
        result.capture = features[Index(PluginId::Capture)]->capture;
    if (Has(PluginId::Wallpaper))
        result.wallpaper = features[Index(PluginId::Wallpaper)]->wallpaper;
    return result;
}
const GroupApi* Plugins::Groups() const {
    return Has(PluginId::Groups) ? features[Index(PluginId::Groups)]->groups : nullptr;
}
std::optional<int> Plugins::Helper(const std::wstring& args, const std::wstring& config) {
    auto item = std::ranges::find_if(catalog, [&](auto& entry) { return entry.helperPrefix && args.starts_with(entry.helperPrefix); });
    if (item == std::end(catalog))
        return {};
    if (!Read(TraySupport::ReadText(config)).Has(item->id) || !Load(item->id, config.substr(0, config.find_last_of(L'\\'))))
        return ERROR_INVALID_PARAMETER;
    auto helper = features[Index(item->id)]->helper;
    return helper ? helper(args, config) : ERROR_PROC_NOT_FOUND;
}

void Plugins::Configure(Application& app, const std::wstring& text, bool reload) {
    if (InCallback())
        return;
    changing             = true;
    auto        ini      = PortableIni::PluginSections(text);
    const auto& switches = ini[L"[plugins]"];
    extensions.Configure(app, switches);
    auto next = ReadFeatures(switches, ini[L"[sshfs]"]);
    for (auto& item : catalog) {
        if (!next.Has(item.id))
            continue;
        auto i = Index(item.id);
        if (!Load(item.id, app.tray.root) || (features[i]->validate && features[i]->validate(text)))
            next.flags[i] = false;
    }
    bool changed = next != enabled;
    bool reopen  = changed && app.sheet.window;
    // Destroy controls before freeing their window procedures and footer callbacks.
    if (changed) {
        app.panel.Close();
        if (reopen)
            DestroyWindow(app.sheet.window);
    }
    auto previous = enabled;
    enabled       = next;
    for (auto& item : catalog) {
        auto plugin = features[Index(item.id)];
        bool was    = started && previous.Has(item.id);
        if (!Has(item.id)) {
            if (was && plugin->stop)
                plugin->stop();
            if (was && item.id == PluginId::Groups && app.Running())
                app.DisableGroups();
            Unload(item.id);
        } else if (!was || reload) {
            if (plugin->configure)
                plugin->configure(app, text, !was);
            if (item.id == PluginId::Groups)
                plugin->groups->configure(app.tray, !was);
        }
    }
    started = true;
    if (reopen)
        app.ShowSettings();
    changing = false;
}

void Plugins::AppendCommands(HMENU menu) const {
    for (auto& entry : catalog) {
        if (!Has(entry.id))
            continue;
        auto item = features[Index(entry.id)];
        if (item->menu)
            item->menu(menu);
        else
            for (auto& action : item->actions)
                AppendMenuW(menu, MF_STRING, action.id, action.title);
    }
}
void Plugins::AppendSwitches(HMENU menu) const {
    NativeHandles::Unique<HMENU, DestroyMenu> switches(CreatePopupMenu());
    if (!switches)
        return;
    extensions.AppendSwitches(switches);
    for (auto& item : catalog)
        AppendMenuW(switches, MF_STRING | (Has(item.id) ? MF_CHECKED : 0), ToggleId(item.id), item.title);
    if (AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(static_cast<HMENU>(switches)), L"插件"))
        switches.Release();
}

void Plugins::PopulatePanel(PanelWindow& panel) const {
    panel.buttons.clear();
    auto capture = Apis().capture;
    panel.status = capture ? capture->status : nullptr;
    if (!panel.status)
        return;
    for (auto& entry : catalog) {
        if (!Has(entry.id))
            continue;
        for (auto& action : features[Index(entry.id)]->actions)
            if (action.button)
                panel.buttons.emplace_back(action.id, action.button);
    }
}

bool Plugins::Command(Application& app, UINT command) {
    if (command < PluginToggleBase || command > 0xffff) {
        Call guard(*this);
        for (auto item : features) {
            if (!item || !Has(item->id))
                continue;
            auto action = std::ranges::find(item->actions, command, &MenuAction::id);
            if (action != item->actions.end()) {
                action->run(app);
                return true;
            }
        }
        return false;
    }
    if (InCallback() || extensions.Command(app, command))
        return true;
    auto item = std::ranges::find_if(catalog, [command](const Feature& feature) { return ToggleId(feature.id) == command; });
    if (item == std::end(catalog))
        return false;
    HWND owner = app.sheet.window ? app.sheet.window : app.window;
    if (!CanReconfigure(app)) {
        MessageBoxW(owner, L"请先完成截图或更新任务，并应用或取消正在编辑的设置。", L"插件", MB_ICONINFORMATION);
        return true;
    }

    PortableIni::Transaction change(app.tray.ini);
    bool                     on = !Has(item->id);
    PortableIni::SetFlag(change.text, L"[Plugins]", item->key, on);
    std::wstring error;
    if (on && !Load(item->id, app.tray.root)) {
        MessageBoxW(owner, L"请检查 plugins 文件夹中的 DLL 和接口版本。", item->title, MB_ICONERROR);
        return true;
    }
    auto plugin = features[Index(item->id)];
    if (on && plugin->validate)
        if (auto reason = plugin->validate(change.text))
            error = reason;
    if (error.empty() && change.Save(error))
        Configure(app, change.text, false);
    else {
        if (on)
            Unload(item->id);
        MessageBoxW(owner, error.c_str(), item->title, MB_ICONERROR);
    }
    return true;
}
std::optional<LRESULT> Plugins::Message(Application& app, UINT msg, WPARAM w, LPARAM l) {
    Call guard(*this);
    for (auto item : features)
        if (item && Has(item->id) && item->message)
            if (auto result = item->message(app, msg, w, l))
                return result;
    return {};
}

bool Plugins::Busy() const {
    for (auto item : features)
        if (item && Has(item->id) && item->busy && item->busy())
            return true;
    return false;
}

bool Plugins::CanReconfigure(const Application& app) const {
    if (InCallback() || Busy() || app.sheet.HasChanges() || (app.sheet.window && !IsWindowEnabled(app.sheet.window)))
        return false;
    for (auto item : features)
        if (item && Has(item->id) && item->preventUnload && item->preventUnload())
            return false;
    return true;
}

void Plugins::PrepareStop() {
    for (auto item : features)
        if (item && Has(item->id) && item->prepareStop)
            item->prepareStop();
}

void Plugins::Shutdown() {
    changing = true;
    extensions.Shutdown();
    for (auto it = std::rbegin(catalog); it != std::rend(catalog); ++it) {
        auto item = features[Index(it->id)];
        if (item && Has(it->id) && item->stop)
            item->stop();
        Unload(it->id);
    }
    enabled.flags.fill(false);
    started  = false;
    changing = false;
}
