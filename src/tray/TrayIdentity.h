#pragma once
#include "TrayTypes.h"
#include "../config/TrayConfig.h"
#include <map>
#include <set>
#include <vector>
namespace TrayIdentity {
std::wstring StableClass(std::wstring name);
std::wstring GuidKey(const GUID &guid);
std::wstring IconKey(const TrayItem &item, const std::wstring &mode);
std::vector<std::wstring> CandidateKeys(const TrayItem &item, const std::wstring &mode);
std::wstring AssignmentKey(const TrayItem &item, const std::wstring &mode, const std::vector<TrayItem> &icons);
std::wstring RulePath(const std::wstring &key);
bool RuntimeAlive(const RuntimeIdentity &identity);
bool SameRuntime(const TrayItem &first, const TrayItem &second);
// 运行期间的确认结果：不能写入 groups.ini，也不能跨进程重启复用。
struct MatchState {
    std::map<std::wstring, RuntimeIdentity> ruleBindings;
    std::set<std::wstring> pendingRules;
    void Forget(const std::wstring &key) { ruleBindings.erase(key); pendingRules.erase(key); }
};
enum class Scope { Icon, Path, Program };
enum class EditResult { Applied, Changed, Ambiguous, MissingPath };
struct MatchResult { std::wstring group, key, status; bool pending = false; };
// 显式接收配置及运行时状态，不读取主窗口、托盘或其他全局变量。
class Matcher {
  public:
    Matcher(TrayConfig::Settings &settings, MatchState &state) : settings(settings), state(state) {}
    MatchResult FindGroup(const TrayItem &item, const std::map<std::wstring, unsigned> *counts = nullptr) const;
    std::wstring GroupFor(const TrayItem &item, const std::map<std::wstring, unsigned> *counts = nullptr) const;
    void ResolveGroups(std::vector<TrayItem> &list);
    EditResult Assign(Scope scope, const std::wstring &group, const std::vector<int> &selected,
                      const std::vector<TrayItem> &shown, const std::vector<TrayItem> &live);
    void ForgetRule(const std::wstring &key);
  private:
    TrayConfig::Settings &settings;
    MatchState &state;
};
// 一份配置和本次运行的绑定一起复制。匹配器只在调用时借用当前对象，草稿不会引用原件。
struct Grouping {
    TrayConfig::Settings config;
    MatchState bindings;
    Matcher Match() & { return {config, bindings}; }
    void Preview(std::vector<TrayItem> &icons) const {
        auto copy = *this;
        copy.Match().ResolveGroups(icons);
    }
    bool RulesDiffer(const Grouping &other) const;
    bool BindingsDiffer(const Grouping &other) const {
        return bindings.ruleBindings != other.bindings.ruleBindings || bindings.pendingRules != other.bindings.pendingRules;
    }
};
} // namespace TrayIdentity
