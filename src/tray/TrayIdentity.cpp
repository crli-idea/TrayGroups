#include "TrayIdentity.h"
#include "../common/TraySupport.h"
#include <algorithm>
#include <cstring>

namespace TrayIdentity {
using namespace TraySupport;
bool RuntimeAlive(const RuntimeIdentity& identity) {
    if (!identity.Valid() || !IsWindow(identity.owner))
        return false;
    DWORD pid = TraySupport::WindowPid(identity.owner);
    if (pid != identity.pid)
        return false;
    // 无法查询旧进程时保留原绑定和恢复记录，避免误操作另一个窗口。
    auto process = TraySupport::QueryProcess(pid);
    if (!process)
        return true;
    uint64_t started = ProcessStart(process);
    return !started || started == identity.started;
}
std::wstring StableClass(std::wstring name) {
    name = Lower(name);
    // ATL/WinForms include process-specific addresses; never persist those.
    if (name.find(L"atl:") == 0)
        name = L"atl";
    size_t p = name.find(L".app.");
    if (name.find(L"windowsforms") == 0 && p != std::wstring::npos)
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
std::wstring GuidKey(const GUID& guid) {
    wchar_t text[40];
    swprintf_s(text, L"%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", guid.Data1, guid.Data2, guid.Data3, guid.Data4[0], guid.Data4[1],
               guid.Data4[2], guid.Data4[3], guid.Data4[4], guid.Data4[5], guid.Data4[6], guid.Data4[7]);
    return text;
}
std::wstring IconKey(const TrayItem& i, const std::wstring& mode) {
    // 保存的键只用于寻找候选图标；真正隐藏/转发前还必须核对运行时身份。
    // GUID 模式拿不到 GUID 时沿用路径、窗口类、编号，不能编造稳定身份。
    if (i.path.empty())
        return L""; // A PID is not a durable identity.
    std::wstring path = KeyPart(i.path);
    if (mode == L"path")
        return L"path|" + path;
    if (mode == L"path-class")
        return i.ownerClass.empty() ? L"" : L"path-class|" + path + L"|" + KeyPart(StableClass(i.ownerClass));
    if (mode == L"path-guid" && i.usesGuid && !IsEqualGUID(i.guid, GUID{}))
        return mode + L"|" + path + L"|" + GuidKey(i.guid);
    if (mode == L"path-id")
        return mode + L"|" + path + L"|" + Number(i.id);
    auto prefix = mode == L"path-guid" ? L"path-class-id" : mode;
    return prefix + L"|" + path + L"|" + KeyPart(StableClass(i.ownerClass)) + L"|" + (mode == L"path-class-tip" ? KeyPart(i.tip) : Number(i.id));
}
// 精确的旧规则优先。自动模式为单图标保留短键，与 [Paths] 的整路径规则分开。
std::vector<std::wstring> CandidateKeys(const TrayItem& item, const std::wstring& mode) {
    if (item.path.empty())
        return {};
    std::vector<std::wstring> keys{IconKey(item, mode)};
    if (mode == L"path-guid") {
        if (!item.usesGuid && !item.ownerClass.empty())
            keys.push_back(IconKey(item, L"path-class"));
        keys.push_back(IconKey(item, L"path"));
    }
    return keys;
}
using KeyCounts = std::map<std::wstring, unsigned>;
static KeyCounts CountKeys(const std::vector<TrayItem>& icons, const std::wstring& mode) {
    KeyCounts counts;
    for (const auto& item : icons)
        for (const auto& key : CandidateKeys(item, mode))
            ++counts[key];
    return counts;
}
static std::wstring UniqueKey(const std::vector<std::wstring>& keys, const KeyCounts& counts) {
    for (auto it = keys.rbegin(); it != keys.rend(); ++it)
        if (auto found = counts.find(*it); found != counts.end() && found->second == 1)
            return *it;
    return {};
}
std::wstring AssignmentKey(const TrayItem& item, const std::wstring& mode, const std::vector<TrayItem>& icons) {
    return UniqueKey(CandidateKeys(item, mode), CountKeys(icons, mode));
}

struct MatchResult {
    std::wstring group, key, status;
    bool         pending = false;
};
static MatchResult FindGroup(const Grouping& rules, const TrayItem& item, const std::vector<std::wstring>& keys) {
    const auto& [config, bindings] = rules;
    // 单图标规则优先于整路径/程序规则。出现冲突或重复匹配时必须待确认，
    // 不能退回更宽泛的规则，否则容易把同一 Explorer 的其他图标一起隐藏。
    for (const auto& key : keys) {
        auto rule = config.assignments.find(key);
        if (rule == config.assignments.end())
            continue;
        if (bindings.pendingRules.count(key))
            return {{}, key, L"待确认：多个图标符合规则", true};
        auto binding = bindings.ruleBindings.find(key);
        if (key.find(L"path-guid|") != 0 && item.runtime.Valid() && binding != bindings.ruleBindings.end() && !(binding->second == item.runtime)) {
            // 旧窗口失效后可重新匹配唯一的自动规则。点击和恢复仍核对原运行时身份。
            bool automatic = key.find(L"path|") == 0 || key.find(L"path-class|") == 0;
            bool exact     = key.find(L"path-class-id|") == 0 && !item.ownerClass.empty() && !item.usesGuid;
            if ((!automatic && !exact) || !item.addressKnown || RuntimeAlive(binding->second))
                return {{}, key, L"待确认：图标已重新创建", true};
        }
        return {rule->second, key, rule->second.empty() ? L"已单独取消分组" : L"单图标规则匹配"};
    }
    if (auto it = config.pathAssignments.find(Lower(item.path)); it != config.pathAssignments.end())
        return {it->second, {}, L"按完整路径分组"};
    if (auto it = config.programAssignments.find(Lower(item.process)); it != config.programAssignments.end())
        return {it->second, {}, L"按程序名分组"};
    return {{}, {}, L"未分组"};
}
void Grouping::ResolveGroups(std::vector<TrayItem>& list) {
    // 歧义在本次运行中保持待确认，即使重复图标消失，也不自动认领剩下的那个。
    auto counts = CountKeys(list, config.iconMatch);
    for (const auto& count : counts)
        if (count.second > 1 && config.assignments.count(count.first))
            bindings.pendingRules.insert(count.first);
    for (auto& item : list) {
        auto keys  = CandidateKeys(item, config.iconMatch);
        auto match = FindGroup(*this, item, keys);
        item.key   = match.key.empty() ? UniqueKey(keys, counts) : match.key;
        if (item.owner && !item.runtime.Valid() && !match.group.empty()) {
            match.pending = true;
            match.status  = L"待确认：无法核对程序身份";
        }
        item.pending     = match.pending;
        item.matchStatus = match.status;
        item.group       = match.pending ? L"" : match.group;
        if (!match.pending && item.runtime.Valid() && !match.key.empty())
            bindings.ruleBindings[match.key] = item.runtime;
    }
}
bool Grouping::RulesDiffer(const Grouping& other) const {
    const auto& b = other.config;
    return config.iconMatch != b.iconMatch || config.foldIcons != b.foldIcons || config.assignments != b.assignments ||
           config.pathAssignments != b.pathAssignments || config.programAssignments != b.programAssignments;
}

// 整批校验后再改规则。两份快照分别统计一次，避免多选时为每一行重算所有候选键。
EditResult Grouping::Assign(Scope scope, const std::wstring& group, const std::vector<int>& selected, const std::vector<TrayItem>& shown,
                            const std::vector<TrayItem>& live) {
    const auto& mode = config.iconMatch;
    KeyCounts   before, now;
    if (scope == Scope::Icon && !selected.empty()) {
        before = CountKeys(shown, mode);
        now    = CountKeys(live, mode);
    }
    std::vector<std::wstring> keys;
    for (int row : selected) {
        if (row < 0 || size_t(row) >= shown.size())
            return EditResult::Changed;
        const auto& icon = shown[row];
        if (scope == Scope::Path && icon.path.empty())
            return EditResult::MissingPath;
        if (scope != Scope::Icon)
            continue;
        auto candidates = CandidateKeys(icon, mode);
        auto key        = UniqueKey(candidates, before);
        if (icon.owner && (key != UniqueKey(candidates, now) || std::none_of(live.begin(), live.end(), [&](const TrayItem& current) {
                               return SameRuntime(icon, current) && IconKey(current, mode) == IconKey(icon, mode);
                           })))
            return EditResult::Changed;
        if (key.empty())
            return EditResult::Ambiguous;
        keys.push_back(std::move(key));
    }
    for (size_t i = 0; i < selected.size(); ++i) {
        const auto& icon = shown[selected[i]];
        if (scope == Scope::Icon) {
            for (const auto& old : CandidateKeys(icon, mode))
                ForgetRule(old);
            config.assignments[keys[i]] = group;
            if (icon.runtime.Valid())
                bindings.ruleBindings[keys[i]] = icon.runtime;
            continue;
        }
        auto path = Lower(icon.path), program = Lower(icon.process);
        // 作用范围扩大时，同时清掉覆盖该范围的旧规则及其运行时绑定。
        for (auto it = config.assignments.begin(); it != config.assignments.end();) {
            auto key   = (it++)->first;
            auto saved = RulePath(key);
            if (scope == Scope::Path ? saved == path : FileName(saved) == program)
                ForgetRule(key);
        }
        if (scope == Scope::Path)
            config.pathAssignments[path] = group;
        else {
            for (auto it = config.pathAssignments.begin(); it != config.pathAssignments.end();)
                if (FileName(it->first) == program)
                    it = config.pathAssignments.erase(it);
                else
                    ++it;
            config.programAssignments[program] = group;
        }
    }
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
    return a.owner == b.owner && a.id == b.id && a.runtime.Valid() && b.runtime.Valid() && a.runtime == b.runtime && a.usesGuid == b.usesGuid &&
           (!a.usesGuid || !memcmp(&a.guid, &b.guid, sizeof(GUID))) && Lower(a.path) == Lower(b.path) &&
           StableClass(a.ownerClass) == StableClass(b.ownerClass) && a.callback == b.callback;
}

std::wstring RulePath(const std::wstring& key) {
    size_t a = key.find(L'|');
    if (a == std::wstring::npos)
        return L"";
    if (key.find(L"path-") != 0 && key.find(L"path|") != 0)
        return key.substr(0, a);
    size_t b = key.find(L"path|") == 0 ? key.size() : key.find(L'|', a + 1);
    if (b == std::wstring::npos)
        return L"";
    std::wstring out, part = key.substr(a + 1, b - a - 1);
    for (size_t n = 0; n < part.size(); n++) {
        if (part[n] == L'%' && n + 2 < part.size()) {
            wchar_t  hex[3] = {part[n + 1], part[n + 2], 0};
            wchar_t* end    = nullptr;
            long     value  = wcstol(hex, &end, 16);
            if (end == hex + 2) {
                out += (wchar_t)value;
                n += 2;
                continue;
            }
        }
        out += part[n];
    }
    return out;
}
} // namespace TrayIdentity
