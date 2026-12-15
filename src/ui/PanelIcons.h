#pragma once

// Explorer 的工具栏能确认隐藏状态和回调，修改显隐所需的注册地址则可能已经失效。
// 面板允许使用独立核实的回调。后台折叠、恢复和配置细分始终只使用原扫描结果。
static bool HasTrayCallback(const TrayItem &icon) {
    return icon.runtime.Valid() && icon.runtime.owner == icon.owner && icon.runtime.id == icon.id &&
           !icon.path.empty() && icon.callback;
}
static bool PopupEligible(const TrayItem &icon) {
    return !icon.group.empty() && !icon.pending && (icon.state & TBSTATE_HIDDEN) &&
           (icon.addressKnown || HasTrayCallback(icon));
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
static std::map<size_t, std::wstring> PanelHints(const std::vector<TrayItem> &list,
                                                 const TrayConfig::Settings &config,
                                                 const std::vector<TrayItem> &previous) {
    std::map<size_t, std::wstring> hints;
    if (config.iconMatch != L"path-guid")
        return hints;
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
        return hints;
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
        return hints;
    bool overflowOpen = IsWindowVisible(FindWindowW(L"NotifyIconOverflowWindow", nullptr));
    for (const auto &[path, indices] : unknown) {
        auto rule = rules.find(path);
        if (indices.size() != 1 || rule == rules.end() || rule->second.size() != 1)
            continue;
        const auto &key = rule->second.front();
        const auto &icon = list[indices.front()];
        if (icon.pending || !icon.group.empty() || config.assignments.count(icon.key) ||
            config.assignments.at(key).empty() || !(icon.state & TBSTATE_HIDDEN) ||
            !HasTrayCallback(icon))
            continue;
        NOTIFYICONIDENTIFIER id = {};
        id.cbSize = sizeof(id);
        id.hWnd = icon.owner;
        id.uID = icon.id;
        RECT rect = {};
        if (Shell_NotifyIconGetRect(&id, &rect) != E_FAIL)
            continue;
        auto guid = key.substr(key.rfind(L'|') + 1);
        id.hWnd = nullptr;
        id.uID = 0;
        if (uses[guid] != 1 || guid.size() != 36 ||
            FAILED(CLSIDFromString((L"{" + guid + L"}").c_str(), &id.guidItem)) ||
            IsEqualGUID(id.guidItem, GUID_NULL))
            continue;
        HRESULT result = Shell_NotifyIconGetRect(&id, &rect);
        if ((result == S_FALSE || CanReusePanelHint(icon, key, previous, result, overflowOpen)) &&
            CommandMatches(icon))
            hints[indices.front()] = key;
    }
    return hints;
}
static void ApplyPanelHint(TrayItem &copy, const std::wstring &key,
                           const TrayConfig::Settings &config) {
    copy.group = config.assignments.at(key);
    copy.key = key;
    copy.matchStatus = L"仅供面板显示：同路径唯一候选，未核实 GUID";
}
static void AddDisplayHints(std::vector<TrayItem> &list, const TrayConfig::Settings &config) {
    for (const auto &[index, key] : PanelHints(list, config, items))
        ApplyPanelHint(list[index], key, config);
}
