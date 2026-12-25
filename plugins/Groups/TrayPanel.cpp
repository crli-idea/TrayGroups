#include "TrayPanel.h"
#include "../../src/common/TraySupport.h"
#include <algorithm>

namespace TrayPanel {
using namespace TraySupport;
using namespace TrayIdentity;
// 多个工具栏可能同时包含同一项。只要有一处仍可见，就由 Windows 继续显示。
std::vector<TrayItem> UniqueIcons(std::vector<TrayItem> locations, HWND exclude) {
    std::vector<TrayItem>                        result;
    std::map<std::pair<ULONG_PTR, UINT>, size_t> seen;
    for (auto& icon : locations) {
        if (exclude && icon.owner == exclude)
            continue;
        auto [at, fresh] = seen.emplace(std::make_pair((ULONG_PTR)icon.owner, icon.id), result.size());
        if (fresh)
            result.push_back(std::move(icon));
        else if ((result[at->second].state & TBSTATE_HIDDEN) && !(icon.state & TBSTATE_HIDDEN))
            result[at->second] = std::move(icon);
    }
    return result;
}
// Explorer 的工具栏能确认隐藏状态和回调，修改显隐所需的注册地址则可能已经失效。
// 面板允许使用独立核实的回调。后台折叠、恢复和配置细分始终只使用原扫描结果。
bool CanFold(const TrayItem& icon) {
    return !icon.group.empty() && !icon.pending && icon.addressKnown && !(icon.state & TBSTATE_HIDDEN) && icon.HasCallback();
}

// 已隐藏的 GUID 注册可能不再出现在 COM 快照里。仅在同一路径只剩一条未解析规则、
// 一个未知图标，且 Shell 仍识别该 GUID 而不识别窗口＋编号时，给界面一个候选。
// GetRect 返回的坐标可能相同，不能据此确认身份，也不能把候选 GUID 写回扫描结果。
void ResolveHints(std::vector<TrayItem>& list, const TrayConfig::Settings& config, const std::vector<TrayItem>& previous, const Probe& probe) {
    std::set<std::wstring>                         known;
    std::map<std::wstring, std::vector<TrayItem*>> unknown;
    for (auto& icon : list) {
        icon.panelHint.clear();
        if (icon.usesGuid)
            known.insert(GuidKey(icon.guid));
        else if (!icon.addressKnown && !icon.path.empty())
            unknown[Lower(icon.path)].push_back(&icon);
    }
    if (config.iconMatch != L"path-guid" || unknown.empty())
        return;
    std::map<std::wstring, std::vector<const std::wstring*>> unresolved;
    std::map<std::wstring, unsigned>                         uses;
    auto                                                     guidOf = [](const auto& key) { return key.substr(key.rfind(L'|') + 1); };
    for (const auto& [key, group] : config.assignments) {
        if (!key.starts_with(L"path-guid|"))
            continue;
        auto guid = guidOf(key);
        if (!known.contains(guid)) {
            unresolved[RulePath(key)].push_back(&key);
            ++uses[guid];
        }
    }
    for (const auto& [path, icons] : unknown) {
        auto& rules = unresolved[path];
        if (icons.size() != 1 || rules.size() != 1)
            continue;
        auto& icon = *icons.front();
        auto& key  = *rules.front();
        if (icon.pending || !icon.group.empty() || config.assignments.contains(icon.key) || config.assignments.at(key).empty() ||
            !(icon.state & TBSTATE_HIDDEN) || !icon.HasCallback())
            continue;
        auto guid = guidOf(key);
        GUID candidate{};
        if (uses.at(guid) != 1 || !ParseGuid(guid, candidate) || probe.lookup(icon.owner, icon.id, GUID_NULL) != E_FAIL)
            continue;
        auto result = probe.lookup(nullptr, 0, candidate);
        bool reuse  = result == E_FAIL && probe.overflowOpen &&
                      std::ranges::any_of(previous, [&](const auto& old) { return old.panelHint == key && SameRuntime(old, icon); });
        if ((result == S_FALSE || reuse) && probe.commandMatches(icon))
            icon.panelHint = key;
    }
}
void ApplyHint(TrayItem& copy, const TrayConfig::Settings& config) {
    auto rule = config.assignments.find(copy.panelHint);
    if (copy.panelHint.empty() || rule == config.assignments.end())
        return;
    copy.group       = rule->second;
    copy.key         = copy.panelHint;
    copy.matchStatus = L"推测匹配（同一路径只剩一个可能的图标，尚未核实 GUID）";
}
Decision Decide(const TrayItem& icon, const TrayConfig::Settings& config) {
    if (icon.pending)
        return {Status::Pending, {}, L"待确认"};
    if (!icon.panelHint.empty() && !icon.addressKnown && icon.group.empty() && (icon.state & TBSTATE_HIDDEN) && icon.HasCallback()) {
        auto rule = config.assignments.find(icon.panelHint);
        if (rule != config.assignments.end() && !rule->second.empty())
            return {Status::Candidate, rule->second, L"推测匹配"};
    }
    if (icon.group.empty())
        return {Status::NoRule, {}, (icon.state & TBSTATE_HIDDEN) ? L"系统已隐藏" : L"未分组"};
    if (!icon.HasCallback())
        return {Status::NoCallback, icon.group, L"无可用回调"};
    if (!(icon.state & TBSTATE_HIDDEN))
        return {Status::Visible, icon.group, !config.foldIcons ? L"已暂停" : icon.addressKnown ? L"仍在托盘" : L"待核验"};
    if (icon.addressKnown)
        return {Status::Registered, icon.group, L"已折叠"};
    return {Status::Callback, icon.group, L"仅在面板"};
}
Model Build(std::vector<TrayItem> icons, const TrayConfig::Settings& config) {
    // 配置中的组优先，其他组按名称排序，不显示在面板的图标统一排到最后。
    std::map<std::wstring, size_t> ranks;
    for (const auto& name : config.panel.groupOrder)
        ranks.try_emplace(name, ranks.size());
    using GroupKey = std::pair<size_t, std::wstring>;
    std::map<GroupKey, std::vector<std::pair<size_t, Decision>>> groups;
    for (size_t i = 0; i < icons.size(); ++i) {
        auto     row  = Decide(icons[i], config);
        auto     rank = ranks.find(row.group);
        GroupKey key  = row.Shown() ? GroupKey{rank == ranks.end() ? ranks.size() : rank->second, row.group} : GroupKey{ranks.size() + 1, {}};
        groups[key].emplace_back(i, std::move(row));
    }
    Model result;
    result.icons.reserve(icons.size());
    result.rows.reserve(icons.size());
    for (auto& [key, entries] : groups) {
        if (!key.second.empty()) {
            result.groups.push_back({key.second, entries.size()});
            result.count += entries.size();
        }
        for (auto& [i, row] : entries) {
            result.icons.push_back(std::move(icons[i]));
            result.rows.push_back(std::move(row));
        }
    }
    return result;
}
const wchar_t* Reason(Status status) {
    static constexpr const wchar_t* names[] = {L"registered", L"callback", L"guid-candidate", L"pending", L"no-rule", L"no-callback", L"visible"};
    return (size_t)status < std::size(names) ? names[(size_t)status] : L"unknown";
}
std::wstring ProcessName(const TrayItem& icon) {
    auto name = icon.process;
    if (name.size() > 4 && Lower(name.substr(name.size() - 4)) == L".exe")
        name.resize(name.size() - 4);
    return name.empty() ? L"程序图标" : name;
}
std::wstring FriendlyIconName(const TrayItem& icon) {
    auto first = Trim(icon.tip.substr(0, icon.tip.find_first_of(L"\r\n")));
    return first.empty() || first == icon.process ? ProcessName(icon) : first;
}
const TrayItem* ClickTarget(const TrayItem& selected, const std::vector<TrayItem>& current) {
    const TrayItem* target = nullptr;
    for (const auto& icon : current) {
        if (!icon.HasCallback() || !SameRuntime(icon, selected))
            continue;
        if (target)
            return nullptr;
        target = &icon;
    }
    return target;
}
std::vector<std::pair<WPARAM, LPARAM>> CallbackSequence(UINT id, UINT version, int action, POINT pos) {
    std::vector<std::pair<WPARAM, LPARAM>> result;
    // v4 使用坐标，双击只发一次 NIN_SELECT；v3/v4 右键释放后补发菜单通知。
    bool v4  = version >= NOTIFYICON_VERSION_4;
    auto add = [&](UINT event) {
        if (v4)
            result.emplace_back(MAKEWPARAM((short)pos.x, (short)pos.y), MAKELPARAM(event, (WORD)id));
        else
            result.emplace_back(id, event);
    };
    add(WM_MOUSEMOVE);
    add(action == 2 ? WM_RBUTTONDOWN : WM_LBUTTONDOWN);
    add(action == 2 ? WM_RBUTTONUP : v4 ? NIN_SELECT : WM_LBUTTONUP);
    if (action == 2 && version >= NOTIFYICON_VERSION)
        add(WM_CONTEXTMENU);
    if (action == 1) {
        add(WM_LBUTTONDBLCLK);
        if (!v4)
            add(WM_LBUTTONUP);
    }
    return result;
}
} // namespace TrayPanel
