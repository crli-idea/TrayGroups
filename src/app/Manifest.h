#pragma once
#include "../common/Bundle.h"
#include "../common/PluginApi.h"
#include "../common/tg/Form.h"
#include "../config/Profile.h"
#include <vector>

// Metadata is read without loading code. All strings and command IDs belong to the host.
namespace Extensions {
using Bundle::Identifier;
using std::wstring;
struct Field {
    wstring              key, label, type, fallback;
    tg::ui::Range        range{};
    unsigned             limit = 0;
    tg::ui::Presentation view{};
    bool                 Flag() const { return type == L"boolean"; }
    bool                 Text() const { return type == L"string" || type == L"folder"; }
    wstring              Get(const Config::Node& node) const { return node.Get(key, fallback); }
    wstring              Hint() const {
        if (Text() || Flag())
            return {};
        return std::to_wstring(range.min) + L"–" + std::to_wstring(range.max);
    }
    bool Set(Config::Node& node, const wstring& value) const {
        if (Flag()) {
            if (value != L"true" && value != L"false")
                return false;
        } else if (Text()) {
            if (value.size() > limit || value.find_first_of(L"\r\n") != value.npos)
                return false;
        } else {
            if (value.empty() || value.find_first_not_of(L"0123456789") != value.npos)
                return false;
            auto number = std::wcstoul(value.c_str(), nullptr, 10);
            if (number < (unsigned)range.min || number > (unsigned)range.max)
                return false;
            node.Set(key, std::to_wstring(number));
            return true;
        }
        node.Set(key, value);
        return true;
    }
};
struct Action {
    wstring key, title;
    UINT    menu{};
};
struct Manifest {
    wstring                 id, title, version, path;
    wstring                 source;
    std::vector<Field>      fields;
    std::vector<Action>     commands;
    UINT                    edit{};
    bool                    desktop{}, defaultEnabled{}, helper{}, available{}, isolated{};
    static constexpr size_t MaxFields = 7;
    bool                    Values(const Config::Node& source, Config::Node& values) const {
        for (auto& f : fields)
            if ((source.fields.contains(f.key) && !source.At(f.key).value) || !f.Set(values, f.Get(source)))
                return false;
        return true;
    }
    std::vector<TG_Option> Options(const Config::Node& values) const {
        std::vector<TG_Option> result;
        for (auto& [name, node] : values.fields)
            if (node.value)
                result.push_back({name.c_str(), node.value->c_str()});
        return result;
    }
    bool Read(const wstring& folder, const wstring& key, bool packaged = false) {
        auto plain = [](const wstring& path) {
            DWORD attr = GetFileAttributesW(path.c_str());
            return attr != INVALID_FILE_ATTRIBUTES && !(attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
        };
        Config::Node doc;
        auto         file = folder + L"\\plugin.yml";
        if (!Identifier(key) || !plain(file) || !TraySupport::ReadText(file, source) || !Config::Parse(source, doc) || doc.Get(L"id") != key ||
            doc.Get(L"api") != L"3")
            return false;
        isolated = !packaged;
        if (packaged) {
            desktop        = doc.Flag(L"desktop");
            defaultEnabled = doc.Flag(L"default_enabled");
            helper         = doc.Flag(L"helper");
        }
        id         = key;
        title      = doc.Get(L"name");
        version    = doc.Get(L"version");
        auto entry = doc.Get(L"entry", key + L".dll");
        path       = folder + L"\\" + entry;
        if (title.empty() || title.size() > 64 || version.empty() || version.size() > 32 || entry.size() < 5 || !entry.ends_with(L".dll") ||
            !Identifier(TraySupport::Lower(entry.substr(0, entry.size() - 4))) || (packaged && entry != key + L".dll"))
            return false;
        available      = plain(path);
        auto& actions  = doc.At(L"commands");
        auto& settings = doc.At(L"settings");
        if (actions.value || actions.sequence || settings.value || settings.sequence || actions.fields.size() > 32 ||
            settings.fields.size() > MaxFields)
            return false;
        for (auto& [name, label] : actions.fields) {
            if (!Identifier(name) || !label.value || label.value->empty() || label.value->size() > 64)
                return false;
            commands.push_back({name, *label.value});
        }
        for (auto& [name, spec] : settings.fields) {
            Field f{name, spec.Get(L"label", name), spec.Get(L"type"), spec.Get(L"default")};
            if (!Identifier(name) || name == L"enabled" || f.label.empty() || f.label.size() > 32 || !spec.At(L"default").value)
                return false;
            if (f.type == L"integer") {
                auto min = spec.Get(L"min", L"0"), max = spec.Get(L"max", L"65535");
                auto bound = [](const wstring& n) { return !n.empty() && n.size() <= 9 && n.find_first_not_of(L"0123456789") == n.npos; };
                if (!bound(min) || !bound(max))
                    return false;
                f.range = {_wtoi(min.c_str()), _wtoi(max.c_str())};
                if (spec.Get(L"control") == L"slider")
                    f.view.control = tg::ui::Control::Slider;
            } else if (f.Text()) {
                f.limit = 32767;
                if (f.type == L"folder")
                    f.view.control = tg::ui::Control::Folder;
            } else if (!f.Flag())
                return false;
            fields.push_back(std::move(f));
        }
        Config::Node defaults;
        return Values({}, defaults);
    }
};
} // namespace Extensions
