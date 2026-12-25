#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "Application.h"

namespace {
constexpr const Plugin* catalog[]{&ResourcesPlugin, &CapturePlugin, &WallpaperPlugin, &SshfsPlugin, &UpdatePlugin, &GroupsPlugin};
static_assert(std::size(catalog) == PluginCount);

// Edit only the effective key. Preserve unknown plugins, comments, BOM and CRLF.
void SetSwitch(std::wstring& text, const std::wstring& key, bool on) {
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
} // namespace

PluginSet Plugins::Read(const std::wstring& text) {
    auto      fields = PortableIni::Section(text, L"[plugins]");
    PluginSet result;
    for (auto item : catalog) {
        auto key                                    = TraySupport::Lower(item->key);
        bool on                                     = item->configured ? item->configured(text) : !fields.contains(key) || fields[key] == L"1";
        result.flags[static_cast<size_t>(item->id)] = on;
    }
    return result;
}

Plugins::Plugins() : enabled(Read(L"")) {}

std::optional<int> Plugins::Helper(const std::wstring& args, const std::wstring& config) {
    for (auto plugin : catalog)
        if (plugin->helper)
            if (auto result = plugin->helper(args, config))
                return result;
    return {};
}

void Plugins::Configure(Application& app, const std::wstring& text, bool reload) {
    auto next    = Read(text);
    bool changed = next != enabled;
    bool reopen  = changed && app.sheet.window;
    if (changed) {
        app.panel.Close();
        if (reopen)
            DestroyWindow(app.sheet.window);
    }
    auto previous = enabled;
    enabled       = next;
    for (auto plugin : catalog) {
        bool was = started && previous.Has(plugin->id);
        if (!Has(plugin->id)) {
            if (was && plugin->stop)
                plugin->stop(app);
            continue;
        }
        if (plugin->configure && (!was || reload))
            plugin->configure(app, text, !was);
    }
    started = true;
    if (reopen)
        app.ShowSettings();
}

void Plugins::AppendCommands(const Application& app, HMENU menu) const {
    for (auto item : catalog)
        if (Has(item->id) && item->menu)
            item->menu(app, menu);
}

void Plugins::AppendSwitches(HMENU menu) const {
    NativeHandles::Unique<HMENU, DestroyMenu> switches(CreatePopupMenu());
    if (!switches)
        return;
    for (auto item : catalog)
        AppendMenuW(switches, MF_STRING | (Has(item->id) ? MF_CHECKED : 0), ToggleId(item->id), item->title);
    if (AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(static_cast<HMENU>(switches)), L"插件"))
        switches.Release();
}

void Plugins::PopulatePanel(PanelWindow& panel) const {
    panel.buttons.clear();
    panel.status = nullptr;
    for (auto item : catalog)
        if (Has(item->id) && item->panel)
            item->panel(panel, enabled);
}

bool Plugins::Command(Application& app, UINT command) {
    for (auto item : catalog) {
        if (command == ToggleId(item->id)) {
            if (app.sheet.HasChanges()) {
                MessageBoxW(app.sheet.window, L"请先应用或取消正在编辑的设置，再切换插件。", L"插件", MB_ICONINFORMATION);
                return true;
            }
            if (Busy()) {
                MessageBoxW(app.window, L"后台任务正在完成，请稍后切换插件。", L"插件", MB_ICONINFORMATION);
                return true;
            }
            PortableIni::Transaction change(app.tray.ini);
            SetSwitch(change.text, item->key, !Has(item->id));
            if (!Has(item->id) && item->configured && !item->configured(change.text)) {
                MessageBoxW(app.window, item->configurationHint, item->title, MB_ICONINFORMATION);
                return true;
            }
            std::wstring error;
            if (!change.Save(error)) {
                MessageBoxW(app.window, error.c_str(), L"无法保存插件设置", MB_ICONERROR);
                return true;
            }
            DebugLog::Write(std::wstring(L"PLUGIN ") + item->key + (Has(item->id) ? L" disabled" : L" enabled"));
            Configure(app, change.text, false);
            return true;
        }
        if (Has(item->id) && item->command && item->command(app, command))
            return true;
    }
    return false;
}

std::optional<LRESULT> Plugins::Message(Application& app, UINT msg, WPARAM w, LPARAM l) const {
    for (auto item : catalog)
        if (Has(item->id) && item->message)
            if (auto result = item->message(app, msg, w, l))
                return result;
    return {};
}

bool Plugins::Busy() const {
    for (auto item : catalog)
        if (Has(item->id) && item->busy && item->busy())
            return true;
    return false;
}

void Plugins::PrepareStop(Application& app) {
    for (auto item : catalog)
        if (Has(item->id) && item->prepareStop)
            item->prepareStop(app);
}

void Plugins::Shutdown(Application& app) {
    for (auto it = std::rbegin(catalog); it != std::rend(catalog); ++it)
        if (Has((*it)->id) && (*it)->stop)
            (*it)->stop(app);
    started = false;
}
