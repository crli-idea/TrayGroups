#include "TrayConfig.h"
#include "../common/TraySupport.h"
#include "Profile.h"
#include <algorithm>

namespace TrayConfig {
using namespace TraySupport;
std::set<std::wstring> Settings::GroupNames() const {
    std::set<std::wstring> groups;
    for (const auto* rules : {&assignments, &pathAssignments, &programAssignments})
        for (const auto& rule : *rules)
            if (!rule.second.empty())
                groups.insert(rule.second);
    return groups;
}
void Settings::Load(const std::wstring& path) {
    Config::Node profile;
    if (Config::Read(path, profile))
        Parse(profile);
}
void Settings::Parse(const Config::Node& profile) {
    *this        = Settings{};
    auto& groups = profile.Plugin(L"groups");
    auto& host   = profile.At(L"host");
    debugLogging = host.Flag(L"debug_logging", true);
    foldIcons    = groups.Flag(L"fold_original_icons", true);
    auto mode    = groups.Get(L"icon_match");
    if (std::find(std::begin(MatchModes), std::end(MatchModes), mode) != std::end(MatchModes))
        iconMatch = mode;
    auto& fields = groups.At(L"panel");
    auto  number = [&](const wchar_t* key, int& value, Range range) {
        if (auto& text = fields.At(key).value)
            value = std::clamp(_wtoi(text->c_str()), range.min, range.max);
    };
    number(L"width", panel.width, Panel::Width);
    number(L"icon_size", panel.iconSize, Panel::IconSize);
    number(L"columns", panel.columns, Panel::Columns);
    panel.showNames   = fields.Flag(L"show_names", true);
    panel.showCapture = fields.Flag(L"show_capture", true);
    if (auto& order = groups.At(L"order"); order.sequence) {
        panel.groupOrder.clear();
        std::set<std::wstring> seen;
        for (size_t n = 0; n < order.fields.size(); ++n) {
            auto name = order.Get(std::to_wstring(n));
            if (!name.empty() && seen.insert(name).second)
                panel.groupOrder.push_back(name);
        }
    }
    auto read = [&](const wchar_t* name, auto& rules) {
        for (auto& [key, item] : groups.At(name).fields)
            if (item.value)
                rules[key] = *item.value;
    };
    read(L"programs", programAssignments);
    read(L"paths", pathAssignments);
    read(L"icons", assignments);
    auto& window = host.At(L"window");
    if (window.At(L"left").value && window.At(L"top").value)
        position = WindowPosition{_wtoi(window.Get(L"left").c_str()), _wtoi(window.Get(L"top").c_str())};
}
void Settings::Stage(Config::Node& groups) const {
    groups.FlagTo(L"fold_original_icons", foldIcons);
    groups.Set(L"icon_match", iconMatch);
    auto& fields = groups[L"panel"];
    fields.Set(L"width", std::to_wstring(panel.width));
    fields.Set(L"icon_size", std::to_wstring(panel.iconSize));
    fields.Set(L"columns", std::to_wstring(panel.columns));
    fields.FlagTo(L"show_names", panel.showNames);
    fields.FlagTo(L"show_capture", panel.showCapture);
    auto& order    = groups[L"order"];
    order          = {};
    order.sequence = true;
    for (size_t i = 0; i < panel.groupOrder.size(); ++i)
        order.Set(std::to_wstring(i), panel.groupOrder[i]);
    auto write = [&](const wchar_t* name, const auto& rules) {
        auto& target = groups[name];
        target       = {};
        for (auto& [key, value] : rules)
            target.Set(Lower(key), value);
    };
    write(L"programs", programAssignments);
    write(L"paths", pathAssignments);
    write(L"icons", assignments);
}
bool RefineIconRule(const std::wstring& path, const std::wstring& oldKey, const std::wstring& newKey, const std::wstring& group) {
    Config::Transaction change(path);
    auto&               rules = change.root[L"plugins"][L"groups"][L"icons"];
    if (rules.At(oldKey).value != group || rules.fields.contains(newKey))
        return false;
    rules.fields.erase(oldKey);
    rules.Set(newKey, group);
    return change.Save();
}
static void Position(Config::Node& host, int left, int top) {
    host[L"window"].Set(L"left", std::to_wstring(left));
    host[L"window"].Set(L"top", std::to_wstring(top));
}
bool Settings::Save(const std::wstring& path) const {
    Config::Transaction change(path);
    Stage(change.root[L"plugins"][L"groups"]);
    change.root[L"host"].FlagTo(L"debug_logging", debugLogging);
    if (position)
        Position(change.root[L"host"], position->left, position->top);
    return change.Save();
}
bool Settings::SaveWindowPosition(const std::wstring& path, int left, int top) {
    Config::Transaction change(path);
    Position(change.root[L"host"], left, top);
    if (!change.Save())
        return false;
    position = WindowPosition{left, top};
    return true;
}
bool PauseFolding(const std::wstring& path) {
    Config::Transaction change(path);
    change.root[L"plugins"][L"groups"].FlagTo(L"fold_original_icons", false);
    return change.Save();
}
} // namespace TrayConfig
