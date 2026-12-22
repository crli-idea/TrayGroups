#include "TrayPanel.h"
#include "../common/TraySupport.h"
#include <algorithm>
#include <objbase.h>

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

static bool CanReusePanelHint(const TrayItem& icon, const std::wstring& rule, const std::vector<TrayItem>& previous, HRESULT result,
                              bool overflowOpen) {
    if (!overflowOpen || result != E_FAIL)
        return false;
    return std::any_of(previous.begin(), previous.end(), [&](const auto& old) { return old.panelHint == rule && SameRuntime(old, icon); });
}
// 已隐藏的 GUID 注册可能不再出现在 COM 快照里。仅在同一路径只剩一条未解析规则、
// 一个未知图标，且 Shell 仍识别该 GUID 而不识别窗口＋编号时，给界面一个候选。
// GetRect 返回的坐标可能相同，不能据此确认身份，也不能把候选 GUID 写回扫描结果。
void ResolveHints(std::vector<TrayItem>& list, const TrayConfig::Settings& config, const std::vector<TrayItem>& previous, const Probe& probe) {
    for (auto& icon : list)
        icon.panelHint.clear();
    if (config.iconMatch != L"path-guid")
        return;
    std::set<std::wstring>                      known;
    std::map<std::wstring, std::vector<size_t>> unknown;
    for (size_t n = 0; n < list.size(); ++n) {
        const auto& icon = list[n];
        if (icon.usesGuid)
            known.insert(GuidKey(icon.guid));
        else if (!icon.addressKnown && !icon.path.empty())
            unknown[Lower(icon.path)].push_back(n);
    }
    if (unknown.empty())
        return;
    std::map<std::wstring, std::vector<std::wstring>> rules;
    std::map<std::wstring, unsigned>                  uses;
    for (const auto& entry : config.assignments) {
        const auto& key = entry.first;
        if (!key.starts_with(L"path-guid|"))
            continue;
        auto guid = key.substr(key.rfind(L'|') + 1);
        if (!known.count(guid)) {
            rules[RulePath(key)].push_back(key);
            ++uses[guid];
        }
    }
    if (rules.empty())
        return;
    for (const auto& [path, indices] : unknown) {
        auto rule = rules.find(path);
        if (indices.size() != 1 || rule == rules.end() || rule->second.size() != 1)
            continue;
        const auto& key  = rule->second.front();
        auto&       icon = list[indices.front()];
        if (icon.pending || !icon.group.empty() || config.assignments.count(icon.key) || config.assignments.at(key).empty() ||
            !(icon.state & TBSTATE_HIDDEN) || !icon.HasCallback())
            continue;
        if (probe.lookup(icon.owner, icon.id, GUID_NULL) != E_FAIL)
            continue;
        auto guid      = key.substr(key.rfind(L'|') + 1);
        GUID candidate = {};
        if (uses[guid] != 1 || guid.size() != 36 || FAILED(CLSIDFromString((L"{" + guid + L"}").c_str(), &candidate)) ||
            IsEqualGUID(candidate, GUID_NULL))
            continue;
        HRESULT result = probe.lookup(nullptr, 0, candidate);
        if ((result == S_FALSE || CanReusePanelHint(icon, key, previous, result, probe.overflowOpen)) && probe.commandMatches(icon))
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
    std::map<GroupKey, std::vector<size_t>> groups;
    std::vector<Decision>                   decisions;
    decisions.reserve(icons.size());
    for (size_t i = 0; i < icons.size(); ++i) {
        const auto& row      = decisions.emplace_back(Decide(icons[i], config));
        auto        rank     = ranks.find(row.group);
        auto        priority = rank == ranks.end() ? ranks.size() : rank->second;
        groups[row.Shown() ? GroupKey{priority, row.group} : GroupKey{ranks.size() + 1, {}}].push_back(i);
    }
    Model result;
    result.icons.reserve(icons.size());
    result.rows.reserve(icons.size());
    for (const auto& [key, indices] : groups) {
        if (!key.second.empty()) {
            result.groups.push_back({key.second, indices.size()});
            result.count += indices.size();
        }
        for (auto i : indices) {
            result.icons.push_back(std::move(icons[i]));
            result.rows.push_back(std::move(decisions[i]));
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
    auto                                   add = [&](UINT event) {
        if (version >= NOTIFYICON_VERSION_4)
            result.emplace_back(MAKEWPARAM((short)pos.x, (short)pos.y), MAKELPARAM(event, (WORD)id));
        else
            result.emplace_back(id, event);
    };
    add(WM_MOUSEMOVE);
    if (action == 2) {
        // Explorer 在 v3/v4 松键后再通知菜单。应用可能只处理其中一种消息。
        for (UINT event : {WM_RBUTTONDOWN, WM_RBUTTONUP})
            add(event);
        if (version >= NOTIFYICON_VERSION)
            add(WM_CONTEXTMENU);
    } else {
        add(WM_LBUTTONDOWN);
        add(version >= NOTIFYICON_VERSION_4 ? NIN_SELECT : WM_LBUTTONUP);
        if (action == 1) {
            add(WM_LBUTTONDBLCLK);
            // 双击只激活一次。重复 NIN_SELECT 会立即收起刚弹出的菜单。
            if (version < NOTIFYICON_VERSION_4)
                add(WM_LBUTTONUP);
        }
    }
    return result;
}
} // namespace TrayPanel
