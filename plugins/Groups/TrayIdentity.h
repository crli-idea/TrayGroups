#pragma once
#include "../../src/config/TrayConfig.h"
#include "TrayTypes.h"
#include <map>
#include <set>
#include <vector>
namespace TrayIdentity {
std::wstring              StableClass(std::wstring name);
bool                      ParseGuid(const std::wstring& text, GUID& guid);
std::wstring              GuidKey(const GUID& guid);
std::wstring              IconKey(const TrayItem& item, const std::wstring& mode);
std::vector<std::wstring> CandidateKeys(const TrayItem& item, const std::wstring& mode);
// 仅在本次扫描或编辑期间存在。keys 按精确到宽泛排列，反向查找最短唯一键。
struct IconIndex {
    std::vector<std::vector<std::wstring>>      keys;
    std::map<std::wstring, std::vector<size_t>> rows;
    IconIndex(const std::vector<TrayItem>& icons, const std::wstring& mode);
    std::wstring Unique(size_t row) const;
};
std::wstring RulePath(const std::wstring& key);
bool         RuntimeAlive(const RuntimeIdentity& identity);
bool         RecoveryMatches(const Hidden& record, const TrayItem& item);
bool         SameRuntime(const TrayItem& first, const TrayItem& second);
// 运行期间的确认结果：不能写入 groups.yml，也不能跨进程重启复用。
struct MatchState {
    std::map<std::wstring, RuntimeIdentity> ruleBindings;
    std::set<std::wstring>                  pendingRules;
    bool                                    operator==(const MatchState&) const = default;
    void                                    Forget(const std::wstring& key) {
        ruleBindings.erase(key);
        pendingRules.erase(key);
    }
};
enum class Scope { Icon, Path, Program };
enum class EditResult { Applied, Changed, Ambiguous, MissingPath };
// 配置和运行时绑定拥有相同的生命周期。预览在独立副本上匹配。
struct Grouping {
    TrayConfig::Settings config;
    MatchState           bindings;
    IconIndex            ResolveGroups(std::vector<TrayItem>& icons);
    void                 Preview(std::vector<TrayItem>& icons) const { Grouping(*this).ResolveGroups(icons); }

    EditResult Assign(Scope scope, const std::wstring& group, const std::vector<int>& selected, const std::vector<TrayItem>& shown,
                      const std::vector<TrayItem>& live);
    void       ForgetRule(const std::wstring& key) {
        config.assignments.erase(key);
        bindings.Forget(key);
    }
    bool RulesDiffer(const Grouping& other) const {
        const auto& b = other.config;
        return config.iconMatch != b.iconMatch || config.foldIcons != b.foldIcons || config.assignments != b.assignments ||
               config.pathAssignments != b.pathAssignments || config.programAssignments != b.programAssignments;
    }
};
} // namespace TrayIdentity
