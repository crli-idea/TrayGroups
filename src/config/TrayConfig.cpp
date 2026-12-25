#include "TrayConfig.h"
#include "../common/TraySupport.h"
#include "Profile.h"
#include <algorithm>

namespace TrayConfig {
using namespace TraySupport;
// 三类规则的 YAML 名称与成员只定义一次，读、写和列出分组都用同一张表。
static constexpr std::pair<const wchar_t*, decltype(&Settings::assignments)> RuleSets[]{{L"programs", &Settings::programAssignments},
                                                                                        {L"paths", &Settings::pathAssignments},
                                                                                        {L"icons", &Settings::assignments}};
std::set<std::wstring>                                                       Settings::GroupNames() const {
    std::set<std::wstring> groups;
    for (auto [name, member] : RuleSets)
        for (const auto& rule : this->*member)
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
    if (std::ranges::find(MatchModes, mode) != std::end(MatchModes))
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
    for (auto [name, member] : RuleSets)
        for (auto& [key, item] : groups.At(name).fields)
            if (item.value)
                (this->*member)[key] = *item.value;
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
    for (auto [name, member] : RuleSets) {
        auto& target = groups[name];
        target       = {};
        for (auto& [key, value] : this->*member)
            target.Set(Lower(key), value);
    }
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
