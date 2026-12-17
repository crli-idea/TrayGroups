#include "TrayPanel.h"
#include "../common/TraySupport.h"
#include <algorithm>
#include <objbase.h>

namespace TrayPanel {
using namespace TraySupport;
using namespace TrayIdentity;
// 多个工具栏可能同时包含同一项。只要有一处仍可见，就由 Windows 继续显示。
std::vector<TrayItem> UniqueIcons(std::vector<TrayItem> locations, HWND exclude) {
    std::vector<TrayItem> result;
    std::map<std::pair<ULONG_PTR, UINT>, size_t> seen;
    for (auto &icon : locations) {
        if (exclude && icon.owner == exclude)
            continue;
        auto [at, fresh] =
            seen.emplace(std::make_pair((ULONG_PTR)icon.owner, icon.id), result.size());
        if (fresh)
            result.push_back(std::move(icon));
        else if ((result[at->second].state & TBSTATE_HIDDEN) && !(icon.state & TBSTATE_HIDDEN))
            result[at->second] = std::move(icon);
    }
    return result;
}

// Explorer 的工具栏能确认隐藏状态和回调，修改显隐所需的注册地址则可能已经失效。
// 面板允许使用独立核实的回调。后台折叠、恢复和配置细分始终只使用原扫描结果。
static bool HasTrayCallback(const TrayItem &icon) {
    return icon.runtime.Valid() && icon.runtime.owner == icon.owner && icon.runtime.id == icon.id &&
           !icon.path.empty() && icon.callback;
}
bool CanFold(const TrayItem &icon) {
    return !icon.group.empty() && !icon.pending && icon.addressKnown &&
           !(icon.state & TBSTATE_HIDDEN) && HasTrayCallback(icon);
}

static bool CanReusePanelHint(const TrayItem &icon, const std::wstring &rule,
                              const std::vector<TrayItem> &previous, HRESULT result,
                              bool overflowOpen) {
    if (!overflowOpen || result != E_FAIL)
        return false;
    return std::any_of(previous.begin(), previous.end(), [&](const auto &old) {
        return old.panelHint == rule && SameRuntime(old, icon);
    });
}
// 已隐藏的 GUID 注册可能不再出现在 COM 快照里。仅在同一路径只剩一条未解析规则、
// 一个未知图标，且 Shell 仍识别该 GUID 而不识别窗口＋编号时，给界面一个候选。
// GetRect 返回的坐标可能相同，不能据此确认身份，也不能把候选 GUID 写回扫描结果。
void ResolveHints(std::vector<TrayItem> &list, const TrayConfig::Settings &config,
                  const std::vector<TrayItem> &previous, const Probe &probe) {
    for (auto &icon : list)
        icon.panelHint.clear();
    if (config.iconMatch != L"path-guid")
        return;
    std::set<std::wstring> known;
    std::map<std::wstring, std::vector<size_t>> unknown;
    for (size_t n = 0; n < list.size(); ++n) {
        const auto &icon = list[n];
        if (icon.usesGuid)
            known.insert(GuidKey(icon.guid));
        else if (!icon.addressKnown && !icon.path.empty())
            unknown[Lower(icon.path)].push_back(n);
    }
    if (unknown.empty())
        return;
    std::map<std::wstring, std::vector<std::wstring>> rules;
    std::map<std::wstring, unsigned> uses;
    for (const auto &entry : config.assignments) {
        const auto &key = entry.first;
        if (key.find(L"path-guid|") != 0)
            continue;
        auto guid = key.substr(key.rfind(L'|') + 1);
        if (!known.count(guid)) {
            rules[RulePath(key)].push_back(key);
            ++uses[guid];
        }
    }
    if (rules.empty())
        return;
    for (const auto &[path, indices] : unknown) {
        auto rule = rules.find(path);
        if (indices.size() != 1 || rule == rules.end() || rule->second.size() != 1)
            continue;
        const auto &key = rule->second.front();
        auto &icon = list[indices.front()];
        if (icon.pending || !icon.group.empty() || config.assignments.count(icon.key) ||
            config.assignments.at(key).empty() || !(icon.state & TBSTATE_HIDDEN) ||
            !HasTrayCallback(icon))
            continue;
        if (probe.lookup(icon.owner, icon.id, GUID_NULL) != E_FAIL)
            continue;
        auto guid = key.substr(key.rfind(L'|') + 1);
        GUID candidate = {};
        if (uses[guid] != 1 || guid.size() != 36 ||
            FAILED(CLSIDFromString((L"{" + guid + L"}").c_str(), &candidate)) ||
            IsEqualGUID(candidate, GUID_NULL))
            continue;
        HRESULT result = probe.lookup(nullptr, 0, candidate);
        if ((result == S_FALSE ||
             CanReusePanelHint(icon, key, previous, result, probe.overflowOpen)) &&
            probe.commandMatches(icon))
            icon.panelHint = key;
    }
}
void ApplyHint(TrayItem &copy, const TrayConfig::Settings &config) {
    auto rule = config.assignments.find(copy.panelHint);
    if (copy.panelHint.empty() || rule == config.assignments.end())
        return;
    copy.group = rule->second;
    copy.key = copy.panelHint;
    copy.matchStatus = L"推测匹配（同一路径只剩一个可能的图标，尚未核实 GUID）";
}
Decision Decide(const TrayItem &icon, const TrayConfig::Settings &config) {
    if (icon.pending)
        return {Status::Pending, {}};
    if (!icon.panelHint.empty() && !icon.addressKnown && icon.group.empty() &&
        (icon.state & TBSTATE_HIDDEN) && HasTrayCallback(icon)) {
        auto rule = config.assignments.find(icon.panelHint);
        if (rule != config.assignments.end() && !rule->second.empty())
            return {Status::Candidate, rule->second};
    }
    if (icon.group.empty())
        return {Status::NoRule, {}};
    if (!HasTrayCallback(icon))
        return {Status::NoCallback, icon.group};
    if (!(icon.state & TBSTATE_HIDDEN))
        return {Status::Visible, icon.group};
    return {icon.addressKnown ? Status::Registered : Status::Callback, icon.group};
}
Model Build(const std::vector<TrayItem> &icons, const TrayConfig::Settings &config) {
    Model result;
    result.rows.reserve(icons.size());
    std::map<std::wstring, std::vector<size_t>> groups;
    for (size_t n = 0; n < icons.size(); ++n) {
        result.rows.push_back(Decide(icons[n], config));
        const auto &row = result.rows.back();
        if (row.Shown()) {
            groups[row.group].push_back(n);
            ++result.count;
        }
    }
    for (const auto &name : config.panel.groupOrder) {
        auto found = groups.find(name);
        if (found != groups.end()) {
            result.groups.push_back({name, std::move(found->second)});
            groups.erase(found);
        }
    }
    for (auto &[name, indices] : groups)
        result.groups.push_back({name, std::move(indices)});
    return result;
}
std::vector<size_t> DisplayOrder(const Model &model) {
    std::vector<size_t> order;
    order.reserve(model.rows.size());
    for (const auto &group : model.groups)
        order.insert(order.end(), group.indices.begin(), group.indices.end());
    for (size_t n = 0; n < model.rows.size(); ++n)
        if (!model.rows[n].Shown())
            order.push_back(n);
    return order;
}
const wchar_t *Reason(Status status) {
    switch (status) {
    case Status::Registered:
        return L"registered";
    case Status::Callback:
        return L"callback";
    case Status::Candidate:
        return L"guid-candidate";
    case Status::Pending:
        return L"pending";
    case Status::NoRule:
        return L"no-rule";
    case Status::NoCallback:
        return L"no-callback";
    case Status::Visible:
        return L"visible";
    }
    return L"unknown";
}
std::wstring ProcessName(const TrayItem &icon) {
    auto name = icon.process;
    if (name.size() > 4 && Lower(name.substr(name.size() - 4)) == L".exe")
        name.resize(name.size() - 4);
    return name.empty() ? L"程序图标" : name;
}
std::wstring FriendlyIconName(const TrayItem &icon) {
    auto first = Trim(icon.tip.substr(0, icon.tip.find_first_of(L"\r\n")));
    return first.empty() || first == icon.process ? ProcessName(icon) : first;
}
const TrayItem *ClickTarget(const TrayItem &selected, const std::vector<TrayItem> &current) {
    const TrayItem *target = nullptr;
    for (const auto &icon : current) {
        if (!HasTrayCallback(icon) || !SameRuntime(icon, selected))
            continue;
        if (target)
            return nullptr;
        target = &icon;
    }
    return target;
}
std::vector<std::pair<WPARAM, LPARAM>> CallbackSequence(UINT id, UINT version, int action,
                                                        POINT pos) {
    std::vector<std::pair<WPARAM, LPARAM>> result;
    auto add = [&](UINT event) {
        if (version >= 4)
            result.push_back({MAKEWPARAM((short)pos.x, (short)pos.y), MAKELPARAM(event, (WORD)id)});
        else
            result.push_back({id, event});
    };
    add(WM_MOUSEMOVE);
    if (action == 2) {
        add(WM_RBUTTONDOWN);
        // Explorer 在 v3/v4 松键后再通知菜单。应用可能只处理其中一种消息。
        add(WM_RBUTTONUP);
        if (version >= NOTIFYICON_VERSION)
            add(WM_CONTEXTMENU);
    } else {
        add(WM_LBUTTONDOWN);
        add(version >= 4 ? NIN_SELECT : WM_LBUTTONUP);
        if (action == 1) {
            add(WM_LBUTTONDBLCLK);
            add(version >= 4 ? NIN_SELECT : WM_LBUTTONUP);
        }
    }
    return result;
}
} // namespace TrayPanel
