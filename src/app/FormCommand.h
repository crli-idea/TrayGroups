#pragma once
#include "../capture/Format.h"
#include "../update/UpdateProtocol.h"
#include "Application.h"

// 无界面入口只处理已声明的表单，不接受任意 YAML 路径。
namespace FormCommand {
using namespace TraySupport;
using std::wstring;
inline constexpr ULONG_PTR Request = 0x54474631;
enum Result { Ok = 1, Invalid, Busy, Failed };
inline wstring Quote(const wstring& s) {
    return Json(s, true);
}

template <class T, class Fields>
Result Run(Application& app, const Fields& fields, T model, int count, wchar_t** args, bool commit, wstring& output,
           const Extensions::Manifest* spec = nullptr) {
    wstring verb    = args[2];
    bool    preview = count > 3 && !wcscmp(args[3], L"--dry-run");
    if (commit && (verb != L"set" || preview))
        return Invalid;
    if (verb == L"schema" && count == 3) {
        output = L"[";
        for (auto& f : fields) {
            if (output.size() > 1)
                output += L",";
            output += L"{\"key\":" + Quote(f.key) + L",\"label\":" + Quote(f.label) + L",\"type\":" +
                      Quote(f.Flag()   ? L"boolean"
                            : f.Text() ? L"string"
                                       : L"integer");
            if (!f.Flag() && !f.Text())
                output += L",\"min\":" + std::to_wstring(f.range.min) + L",\"max\":" + std::to_wstring(f.range.max);
            if (f.limit)
                output += L",\"maxLength\":" + std::to_wstring(f.limit);
            auto& view = f.view;
            if (*view.group)
                output += L",\"group\":" + Quote(view.group);
            if (*view.requiresFeature)
                output += L",\"requiresFeature\":" + Quote(view.requiresFeature);
            if (view.control == tg::ui::Control::Slider)
                output += L",\"control\":\"slider\"";
            if (view.control == tg::ui::Control::Folder)
                output += L",\"control\":\"folder\"";
            if (!view.presets.empty()) {
                output += L",\"presets\":[";
                for (auto v : view.presets)
                    output += Quote(v) + L",";
                output.back() = L']';
            }
            output += L"}";
        }
        output += L"]";
        return Ok;
    }
    int first = preview ? 4 : 3;
    if (verb == L"set" ? count <= first : verb != L"show" || count != 3)
        return Invalid;
    constexpr bool      panel = std::is_same_v<T, TrayConfig::Panel>;
    Config::Transaction tx(app.tray.profilePath);
    if (!tx.Valid())
        return Failed;
    auto& plugin = tx.root[L"plugins"][spec ? spec->id : (panel ? L"groups" : L"capture")];
    auto& node   = panel ? plugin[L"panel"] : plugin;
    if constexpr (panel) {
        TrayConfig::Settings config;
        config.Parse(tx.root);
        model = std::move(config.panel);
    } else if constexpr (std::is_same_v<T, Config::Node>) {
        model = plugin;
    } else {
        for (auto& f : fields)
            if (auto& value = node.At(f.key).value)
                f.Set(model, *value);
    }
    std::set<wstring> keys;
    for (int i = first; i < count; ++i) {
        wstring param = args[i];
        auto    pos   = param.find(L'=');
        auto    key   = param.substr(0, pos);
        auto    f     = std::ranges::find_if(fields, [&](const auto& f) { return key == f.key; });
        if (pos == param.npos || f == std::end(fields) || !keys.insert(key).second || !f->Set(model, Trim(param.substr(pos + 1)))) {
            output = L"{\"error\":" + Quote(key) + L"}";
            return Invalid;
        }
        node.Set(f->key, f->Get(model));
    }
    if constexpr (std::is_same_v<T, Config::Node>) {
        Config::Node validated;
        for (auto& field : fields) {
            if ((model.fields.contains(field.key) && !model.At(field.key).value) || !field.Set(validated, field.Get(model))) {
                output = L"{\"error\":" + Quote(field.key) + L"}";
                return Invalid;
            }
        }
        model = std::move(validated);
    }
    if constexpr (std::is_same_v<T, CaptureTimer::Preferences>) {
        if (auto bad = CaptureTimer::InvalidOutput(model.directory, model.format); bad && verb == L"set") {
            output = L"{\"error\":" + Quote(bad) + L"}";
            return Invalid;
        }
    }
    if (commit) {
        wstring error;
        if (GetFileAttributesW(app.tray.profilePath.c_str()) == INVALID_FILE_ATTRIBUTES || !tx.Save(error))
            return Failed;
        if (app.window) {
            Plugins::Call guard(app.plugins);
            if constexpr (std::is_same_v<T, Config::Node>) {
                app.plugins.Changed(spec->id, model);
                return Ok;
            } else if constexpr (panel) {
                model.groupOrder            = std::move(app.tray.rules.config.panel.groupOrder);
                app.tray.rules.config.panel = std::move(model);
                app.panel.Close();
            } else if (auto p = app.plugins.Enabled().Get(L"capture"); p && p->reload)
                p->reload(app, plugin);
            app.sheet.ReloadForm(panel ? AppearancePage : CapturePage, plugin);
            app.RefreshStatus();
        }
        return Ok;
    }
    output = L"{";
    for (auto& f : fields) {
        if (output.size() > 1)
            output += L",";
        auto value = f.Get(model);
        output += Quote(f.key) + L":" + (f.Text() ? Quote(value) : value);
    }
    output += L"}";
    return Ok;
}
struct Arguments {
    int       count = 0;
    wchar_t** args;
    explicit Arguments(const wchar_t* line) : args(CommandLineToArgvW(line, &count)) {}
    ~Arguments() { LocalFree(args); }
    Arguments(const Arguments&) = delete;
    bool Plugin() const { return count >= 2 && !wcscmp(args[0], L"--plugin"); }
    bool Writes() const { return Plugin() ? count > 2 : count > 3 && !wcscmp(args[2], L"set") && wcscmp(args[3], L"--dry-run"); }
};
inline Result Execute(Application& app, const Arguments& command, bool commit, wstring& output) {
    auto args  = command.args;
    auto count = command.count;
    if (command.Plugin()) {
        app.plugins.Scan(app.tray.root);
        wstring verb = args[1];
        if (count == 2 && verb == L"list" && !commit) {
            Config::Node profile;
            if (!Config::Read(app.tray.profilePath, profile))
                return Failed;
            HWND resident = FindWindowW(Update::HostClass, nullptr);
            if (resident && _wcsicmp(ProcessPath(QueryProcess(WindowPid(resident))).c_str(), ExePath().c_str()))
                resident = nullptr;
            output = app.plugins.List(profile, resident);
            return Ok;
        }
        bool run = verb == L"run" && count == 4;
        if (!run && !(count == 3 && (verb == L"enable" || verb == L"disable")))
            return Invalid;
        if (!commit)
            return Ok;
        if (!app.window)
            return Busy;
        return (run ? app.plugins.Invoke(args[2], args[3]) : app.plugins.Switch(app, args[2], verb == L"enable")) ? Ok : Invalid;
    }
    if (count < 3 || wcscmp(args[0], L"--form"))
        return Invalid;
    if (!wcscmp(args[1], L"capture"))
        return Run(app, CaptureTimer::Fields, CaptureTimer::Preferences{}, count, args, commit, output);
    if (!wcscmp(args[1], L"panel"))
        return Run(app, TrayConfig::PanelFields, TrayConfig::Panel{}, count, args, commit, output);
    app.plugins.Scan(app.tray.root);
    auto spec = app.plugins.Find(args[1]);
    if (spec && !spec->fields.empty())
        return Run(app, spec->fields, Config::Node{}, count, args, commit, output, spec);
    return Invalid;
}
// 响应只返回固定状态码；接收端总是重新解析和校验请求。
inline LRESULT Receive(Application& app, const COPYDATASTRUCT* packet) {
    if (!packet || (packet->dwData != Request && packet->dwData != Plugins::StatusRequest) || packet->cbData < 2 || packet->cbData > 65536 ||
        packet->cbData % 2 || !packet->lpData)
        return Invalid;
    auto line = static_cast<const wchar_t*>(packet->lpData);
    auto n    = packet->cbData / sizeof(wchar_t);
    if (line[n - 1] || wcslen(line) != n - 1)
        return Invalid;
    if (packet->dwData == Plugins::StatusRequest)
        return app.plugins.Status(line);
    if (!app.Running() || !app.plugins.CanReconfigure(app))
        return Busy;
    wstring ignored;
    return Execute(app, Arguments(line), true, ignored);
}
inline int Dispatch(Application& app, const wstring& line, HWND existing) {
    wstring   output;
    Arguments command(line.c_str());
    auto      result = Execute(app, command, false, output);
    if (result == Ok && command.Writes()) {
        output.clear();
        if (existing) {
            auto process = QueryProcess(WindowPid(existing));
            if (_wcsicmp(ProcessPath(process).c_str(), ExePath().c_str()))
                result = Busy;
            else {
                COPYDATASTRUCT packet{Request, (DWORD)((line.size() + 1) * sizeof(wchar_t)), (void*)line.c_str()};
                DWORD_PTR      reply = 0;
                if (!SendMessageTimeoutW(existing, WM_COPYDATA, 0, (LPARAM)&packet, SMTO_BLOCK | SMTO_ABORTIFHUNG, 5000, &reply) || reply < Ok ||
                    reply > Failed)
                    result = Failed;
                else
                    result = (Result)reply;
            }
        } else if (command.Plugin())
            result = Busy;
        else {
            InstanceLock lock(1000);
            result = lock.acquired ? Execute(app, command, true, output) : Busy;
        }
        if (result == Ok)
            output = command.Plugin() ? L"{\"ok\":true}" : L"{\"saved\":true}";
    }
    if (output.empty())
        output = result == Busy ? L"{\"error\":\"busy\"}" : result == Failed ? L"{\"error\":\"unconfirmed\"}" : L"{\"error\":\"invalid arguments\"}";
    int failed = Output(Utf8(output + L"\r\n"), result == Ok ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE);
    return result == Ok ? failed : result;
}
} // namespace FormCommand
