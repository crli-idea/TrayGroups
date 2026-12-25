#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "Application.h"
#include "SshfsWatch.h"

namespace {
using TraySupport::Lower;
struct Feature {
    PluginId       id;
    const wchar_t* key;
    const wchar_t* title;
};
constexpr Feature catalog[]{
    {PluginId::Resources, L"Resources", L"资源占用"},   {PluginId::Capture, L"Capture", L"定时截图"},
    {PluginId::Wallpaper, L"Wallpaper", L"显示器壁纸"}, {PluginId::Sshfs, L"SSHFS", L"SSHFS 自动恢复"},
    {PluginId::Update, L"Update", L"检查更新"},         {PluginId::Groups, L"Groups", L"图标分组与隐藏"},
};
static_assert(std::size(catalog) == PluginCount);
constexpr size_t Index(PluginId id) {
    return static_cast<size_t>(id);
}
} // namespace

// Edit only the effective key. Preserve unknown plugins, comments, BOM and CRLF.
void Plugins::SetSwitch(std::wstring& text, const std::wstring& key, bool on) {
    std::wstring value  = key + (on ? L"=1" : L"=0");
    auto         name   = TraySupport::Lower(key);
    size_t       header = std::wstring::npos, field = std::wstring::npos, length = 0;
    for (PortableIni::Reader row{text}; row.Next();) {
        if (row.section != L"[plugins]")
            continue;
        if (row.header)
            header = row.next;
        if (row.Field() && row.key == name) {
            field  = text.find(row.line, row.start);
            length = row.line.size();
        }
    }
    std::wstring nl = text.find(L"\r\n") == text.npos ? L"\n" : L"\r\n";
    if (field != text.npos)
        text.replace(field, length, value);
    else if (header != text.npos)
        text.insert(header, (header && text[header - 1] != L'\n' ? nl : L"") + value + nl);
    else
        text += (text.empty() ? L"" : nl) + L"[Plugins]" + nl + value + nl;
}

bool Plugins::Reserved(const std::wstring& key) {
    return std::ranges::any_of(catalog, [&](const auto& item) { return Lower(item.key) == key; });
}
PluginSet Plugins::Read(const std::wstring& text) {
    auto      fields = PortableIni::Section(text, L"[plugins]");
    PluginSet result;
    for (auto& item : catalog) {
        auto key = Lower(item.key);
        bool on  = !fields.contains(key) || fields[key] == L"1";
        if (item.id == PluginId::Sshfs)
            on = !SshfsTarget::Parse(text).drive.empty();
        result.flags[Index(item.id)] = on;
    }
    return result;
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
    auto query   = reinterpret_cast<Query>(GetProcAddress(dll, "TrayGroupsFeatureV1"));
    auto feature = query ? query(__GNUC__ * 100 + __GNUC_MINOR__, sizeof(Application), sizeof(Plugin), DebugLog::Write) : nullptr;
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
        DebugLog::Write(std::wstring(L"PLUGIN unloaded ") + features[i]->key);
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
    if (!args.starts_with(L"--sshfs-"))
        return {};
    auto root = config.substr(0, config.find_last_of(L'\\'));
    if (!Read(TraySupport::ReadText(config)).Has(PluginId::Sshfs) || !Load(PluginId::Sshfs, root))
        return ERROR_INVALID_PARAMETER;
    auto helper = features[Index(PluginId::Sshfs)]->helper;
    return helper ? helper(args, config) : ERROR_PROC_NOT_FOUND;
}

void Plugins::Configure(Application& app, const std::wstring& text, bool reload) {
    if (InCallback())
        return;
    changing = true;
    extensions.Configure(app, text);
    auto next = Read(text);
    for (auto& item : catalog)
        if (next.Has(item.id) && !Load(item.id, app.tray.root))
            next.flags[Index(item.id)] = false;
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
            if (was && plugin && plugin->stop)
                plugin->stop(app);
            Unload(item.id);
        } else if (plugin->configure && (!was || reload))
            plugin->configure(app, text, !was);
    }
    started = true;
    if (reopen)
        app.ShowSettings();
    changing = false;
}

void Plugins::AppendCommands(const Application& app, HMENU menu) const {
    for (auto& entry : catalog) {
        auto item = features[Index(entry.id)];
        if (Has(entry.id) && item->menu)
            item->menu(app, menu);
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
    panel.status = nullptr;
    for (auto& entry : catalog) {
        auto item = features[Index(entry.id)];
        if (Has(entry.id) && item->panel)
            item->panel(panel, enabled);
    }
}

bool Plugins::Command(Application& app, UINT command) {
    if (command >= PluginToggleBase && command <= 0xffff) {
        if (InCallback())
            return true;
        if (extensions.Command(app, command))
            return true;
        for (auto& item : catalog) {
            if (command != ToggleId(item.id))
                continue;
            if (app.sheet.HasChanges() || !CanReconfigure() || (app.sheet.window && !IsWindowEnabled(app.sheet.window))) {
                MessageBoxW(app.sheet.window ? app.sheet.window : app.window, L"请先完成截图或更新任务，并应用或取消正在编辑的设置。", L"插件",
                            MB_ICONINFORMATION);
                return true;
            }
            PortableIni::Transaction change(app.tray.ini);
            bool                     on = !Has(item.id);
            SetSwitch(change.text, item.key, on);
            if (on && !Read(change.text).Has(item.id)) {
                MessageBoxW(app.window, L"请先在 groups.ini 的 [SSHFS] 中填写 Drive 盘符和 Remote 密钥映射路径。", item.title, MB_ICONINFORMATION);
                return true;
            }
            if (on && !Load(item.id, app.tray.root)) {
                MessageBoxW(app.window, L"请检查 plugins 文件夹中的 DLL 和接口版本。", item.title, MB_ICONERROR);
                return true;
            }
            std::wstring error;
            if (!change.Save(error)) {
                if (on)
                    Unload(item.id);
                MessageBoxW(app.window, error.c_str(), L"无法保存插件设置", MB_ICONERROR);
                return true;
            }
            Configure(app, change.text, false);
            return true;
        }
    }
    Call guard(*this);
    for (auto item : features)
        if (item && Has(item->id) && item->command && item->command(app, command))
            return true;
    return false;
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

bool Plugins::CanReconfigure() const {
    if (InCallback() || Busy())
        return false;
    for (auto item : features)
        if (item && Has(item->id) && item->preventUnload && item->preventUnload())
            return false;
    return true;
}

void Plugins::PrepareStop(Application& app) {
    for (auto item : features)
        if (item && Has(item->id) && item->prepareStop)
            item->prepareStop(app);
}

void Plugins::Shutdown(Application& app) {
    changing = true;
    extensions.Shutdown();
    for (auto it = std::rbegin(catalog); it != std::rend(catalog); ++it) {
        auto item = features[Index(it->id)];
        if (item && Has(it->id) && item->stop)
            item->stop(app);
        Unload(it->id);
    }
    enabled.flags.fill(false);
    started  = false;
    changing = false;
}
