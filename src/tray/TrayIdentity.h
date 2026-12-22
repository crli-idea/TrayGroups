#pragma once
#include "../config/TrayConfig.h"
#include "TrayTypes.h"
#include <map>
#include <set>
#include <vector>
namespace TrayIdentity {
std::wstring              StableClass(std::wstring name);
std::wstring              GuidKey(const GUID& guid);
std::wstring              IconKey(const TrayItem& item, const std::wstring& mode);
std::vector<std::wstring> CandidateKeys(const TrayItem& item, const std::wstring& mode);
std::wstring              AssignmentKey(const TrayItem& item, const std::wstring& mode, const std::vector<TrayItem>& icons);
std::wstring              RulePath(const std::wstring& key);
bool                      RuntimeAlive(const RuntimeIdentity& identity);
bool                      SameRuntime(const TrayItem& first, const TrayItem& second);
// 运行期间的确认结果：不能写入 groups.ini，也不能跨进程重启复用。
struct MatchState {
    std::map<std::wstring, RuntimeIdentity> ruleBindings;
    std::set<std::wstring>                  pendingRules;
    void                                    Forget(const std::wstring& key) {
        ruleBindings.erase(key);
        pendingRules.erase(key);
    }
};
enum class Scope { Icon, Path, Program };
enum class EditResult { Applied, Changed, Ambiguous, MissingPath };
struct MatchResult {
    std::wstring group, key, status;
    bool         pending = false;
};
// 配置和运行时绑定拥有相同的生命周期。预览在独立副本上匹配。
struct Grouping {
    TrayConfig::Settings config;
    MatchState           bindings;
    void                 ResolveGroups(std::vector<TrayItem>& icons);
    void                 Preview(std::vector<TrayItem>& icons) const { Grouping(*this).ResolveGroups(icons); }
    MatchResult          FindGroup(const TrayItem& item, const std::map<std::wstring, unsigned>* counts = nullptr) const;
    std::wstring         GroupFor(const TrayItem& item) const { return FindGroup(item).group; }
    EditResult           Assign(Scope scope, const std::wstring& group, const std::vector<int>& selected, const std::vector<TrayItem>& shown,
                                const std::vector<TrayItem>& live);
    void                 ForgetRule(const std::wstring& key) {
        config.assignments.erase(key);
        bindings.Forget(key);
    }
    bool RulesDiffer(const Grouping& other) const;
    bool BindingsDiffer(const Grouping& other) const {
        return bindings.ruleBindings != other.bindings.ruleBindings || bindings.pendingRules != other.bindings.pendingRules;
    }
};
} // namespace TrayIdentity
