#include "TrayIdentity.h"
#include "../../src/common/TraySupport.h"
#include <algorithm>
#include <objbase.h>

namespace TrayIdentity {
using namespace TraySupport;
bool RuntimeAlive(const RuntimeIdentity& identity) {
    if (!identity.Valid() || WindowPid(identity.owner) != identity.pid)
        return false;
    // 无法查询旧进程时保留原绑定和恢复记录，避免误操作另一个窗口。
    auto started = ProcessStart(QueryProcess(identity.pid));
    return !started || started == identity.started;
}
std::wstring StableClass(std::wstring name) {
    name = Lower(name);
    // ATL/WinForms include process-specific addresses; never persist those.
    if (name.starts_with(L"atl:"))
        name = L"atl";
    size_t p = name.find(L".app.");
    if (name.starts_with(L"windowsforms") && p != std::wstring::npos)
        name.resize(p);
    return name;
}
static std::wstring KeyPart(const std::wstring& text) {
    std::wstring   out;
    const wchar_t* hex = L"0123456789abcdef";
    for (wchar_t c : Lower(text))
        if (c == L'%' || c == L'|' || c == L'=' || c == L'\r' || c == L'\n' || c == L'[' || c == L']') {
            out += L'%';
            out += hex[(c >> 4) & 15];
            out += hex[c & 15];
        } else
            out += c;
    return out;
}
bool ParseGuid(const std::wstring& text, GUID& guid) {
    return text.size() == 36 && SUCCEEDED(CLSIDFromString((L"{" + text + L"}").c_str(), &guid)) && !IsEqualGUID(guid, GUID_NULL);
}
std::wstring GuidKey(const GUID& guid) {
    wchar_t text[39];
    return StringFromGUID2(guid, text, std::size(text)) ? Lower(std::wstring(text + 1, 36)) : L"";
}
// 查找规则时精确键优先。新建规则从末尾的短键开始尝试，路径和窗口类各转义一次。
std::vector<std::wstring> CandidateKeys(const TrayItem& icon, const std::wstring& mode) {
    if (icon.path.empty() || (mode == L"path-class" && icon.ownerClass.empty()))
        return {};
    auto path = KeyPart(icon.path);
    if (mode == L"path")
        return {L"path|" + path};
    if (mode == L"path-id")
        return {L"path-id|" + path + L"|" + std::to_wstring(icon.id)};
    if (mode == L"path-guid" && icon.usesGuid && !IsEqualGUID(icon.guid, GUID{}))
        return {L"path-guid|" + path + L"|" + GuidKey(icon.guid), L"path|" + path};
    auto owner = path + L"|" + KeyPart(StableClass(icon.ownerClass));
    if (mode == L"path-class")
        return {L"path-class|" + owner};
    if (mode != L"path-guid")
        return {mode + L"|" + owner + L"|" + (mode == L"path-class-tip" ? KeyPart(icon.tip) : std::to_wstring(icon.id))};
    std::vector<std::wstring> keys{L"path-class-id|" + owner + L"|" + std::to_wstring(icon.id)};
    if (!icon.usesGuid && !icon.ownerClass.empty())
        keys.push_back(L"path-class|" + owner);
    keys.push_back(L"path|" + path);
    return keys;
}
std::wstring IconKey(const TrayItem& icon, const std::wstring& mode) {
    auto keys = CandidateKeys(icon, mode);
    return keys.empty() ? std::wstring{} : std::move(keys.front());
}
IconIndex::IconIndex(const std::vector<TrayItem>& icons, const std::wstring& mode) {
    keys.reserve(icons.size());
    for (size_t n = 0; n < icons.size(); ++n)
        for (const auto& key : keys.emplace_back(CandidateKeys(icons[n], mode)))
            rows[key].push_back(n);
}
std::wstring IconIndex::Unique(size_t row) const {
    const auto& candidates = keys[row];
    for (auto it = candidates.rbegin(); it != candidates.rend(); ++it)
        if (rows.at(*it).size() == 1)
            return *it;
    return {};
}

IconIndex Grouping::ResolveGroups(std::vector<TrayItem>& list) {
    // 歧义在本次运行中保持待确认，即使重复图标消失，也不自动认领剩下的那个。
    IconIndex index(list, config.iconMatch);
    for (const auto& [key, rows] : index.rows)
        if (rows.size() > 1 && config.assignments.contains(key))
            bindings.pendingRules.insert(key);
    for (size_t n = 0; n < list.size(); ++n) {
        auto& item = list[n];
        auto& keys = index.keys[n];
        // 首个单图标规则命中后，冲突或显式取消都不能退回整路径/程序规则。
        auto selected = std::ranges::find_if(keys, [&](const auto& key) { return config.assignments.contains(key); });
        item.key      = selected == keys.end() ? index.Unique(n) : *selected;
        item.pending  = false;
        auto assign   = [&](const std::wstring& group, const wchar_t* status) {
            item.group       = group;
            item.matchStatus = status;
        };
        auto reject = [&](const wchar_t* reason) {
            item.pending = true;
            assign({}, reason);
        };
        if (selected != keys.end()) {
            const auto& key   = *selected;
            const auto& group = config.assignments.at(key);
            assign(group, group.empty() ? L"已单独取消分组" : L"单图标规则匹配");
            auto old = bindings.ruleBindings.find(key);
            if (bindings.pendingRules.contains(key))
                reject(L"待确认：多个图标符合规则");
            else if (!key.starts_with(L"path-guid|") && item.runtime.Valid() && old != bindings.ruleBindings.end() && old->second != item.runtime) {
                // 只有已核实地址且旧窗口已失效的自动规则才能重新绑定。
                bool automatic = key.starts_with(L"path|") || key.starts_with(L"path-class|");
                bool exact     = key.starts_with(L"path-class-id|") && !item.ownerClass.empty() && !item.usesGuid;
                if ((!automatic && !exact) || !item.addressKnown || RuntimeAlive(old->second))
                    reject(L"待确认：图标已重新创建");
            }
            if (!item.pending && item.runtime.Valid())
                bindings.ruleBindings[key] = item.runtime;
        } else if (auto it = config.pathAssignments.find(Lower(item.path)); it != config.pathAssignments.end())
            assign(it->second, L"按完整路径分组");
        else if (auto it = config.programAssignments.find(Lower(item.process)); it != config.programAssignments.end())
            assign(it->second, L"按程序名分组");
        else
            assign({}, L"未分组");
        if (item.owner && !item.runtime.Valid() && !item.group.empty())
            reject(L"待确认：无法核对程序身份");
    }
    return index;
}
// 整批校验后再改规则。两份快照分别统计一次，避免多选时为每一行重算所有候选键。
EditResult Grouping::Assign(Scope scope, const std::wstring& group, const std::vector<int>& selected, const std::vector<TrayItem>& shown,
                            const std::vector<TrayItem>& live) {
    if (selected.empty())
        return EditResult::Applied;
    for (int row : selected) {
        if (size_t(row) >= shown.size())
            return EditResult::Changed;
        if (scope == Scope::Path && shown[row].path.empty())
            return EditResult::MissingPath;
    }
    if (scope == Scope::Icon) {
        IconIndex before(shown, config.iconMatch), now(live, config.iconMatch);
        for (int row : selected) {
            const auto& item = shown[row];
            auto        key  = before.Unique(row);
            if (key.empty())
                return EditResult::Ambiguous;
            if (!item.owner)
                continue;
            const auto& rows = now.rows[key];
            if (rows.size() != 1)
                return EditResult::Changed;
            auto current = rows.front();
            if (!SameRuntime(item, live[current]) || now.Unique(current) != key || before.keys[row].front() != now.keys[current].front())
                return EditResult::Changed;
        }
        for (int row : selected) {
            auto key = before.Unique(row);
            for (const auto& old : before.keys[row])
                ForgetRule(old);
            config.assignments[key] = group;
            if (shown[row].runtime.Valid())
                bindings.ruleBindings[key] = shown[row].runtime;
        }
        return EditResult::Applied;
    }
    // 同一范围只处理一次。整批清理旧的单图标规则，不为每个选中项遍历一次全部规则。
    const bool             byPath = scope == Scope::Path;
    std::set<std::wstring> targets;
    for (int row : selected)
        targets.insert(Lower(byPath ? shown[row].path : shown[row].process));
    for (auto it = config.assignments.begin(); it != config.assignments.end();) {
        auto key  = (it++)->first;
        auto path = RulePath(key);
        if (targets.count(byPath ? path : FileName(path)))
            ForgetRule(key);
    }
    if (!byPath)
        std::erase_if(config.pathAssignments, [&](const auto& rule) { return targets.contains(FileName(rule.first)); });
    auto& destination = byPath ? config.pathAssignments : config.programAssignments;
    for (const auto& target : targets)
        destination[target] = group;
    return EditResult::Applied;
}
bool RecoveryMatches(const Hidden& record, const TrayItem& item) {
    return record.runtime == item.runtime && (record.path.empty() || Lower(record.path) == Lower(item.path)) &&
           (record.ownerClass.empty() || StableClass(record.ownerClass) == StableClass(item.ownerClass)) &&
           (!record.callback || record.callback == item.callback) &&
           (!item.addressKnown || (record.usesGuid == item.usesGuid && (!record.usesGuid || IsEqualGUID(record.guid, item.guid))));
}
bool SameRuntime(const TrayItem& a, const TrayItem& b) {
    // PID 和 HWND 都可能被系统复用；创建时间与回调信息一起核验，避免操作新图标。
    return a.owner == b.owner && a.id == b.id && a.runtime.Valid() && a.runtime == b.runtime && a.usesGuid == b.usesGuid &&
           (!a.usesGuid || IsEqualGUID(a.guid, b.guid)) && Lower(a.path) == Lower(b.path) && StableClass(a.ownerClass) == StableClass(b.ownerClass) &&
           a.callback == b.callback;
}

std::wstring RulePath(const std::wstring& key) {
    if (!key.starts_with(L"path-") && !key.starts_with(L"path|"))
        return {};
    auto a = key.find(L'|');
    auto b = key.starts_with(L"path|") ? key.size() : key.find(L'|', a + 1);
    if (a == key.npos || b == key.npos)
        return {};
    auto out = key.substr(a + 1, b - a - 1);
    // 从替换位置之后继续查找，%257c 只解码一次。
    for (auto n = out.find(L'%'); n != out.npos && n + 2 < out.size(); n = out.find(L'%', n + 1)) {
        wchar_t  hex[] = {out[n + 1], out[n + 2], 0};
        wchar_t* end   = nullptr;
        auto     value = wcstol(hex, &end, 16);
        if (end == hex + 2)
            out.replace(n, 3, 1, (wchar_t)value);
    }
    return out;
}
} // namespace TrayIdentity
