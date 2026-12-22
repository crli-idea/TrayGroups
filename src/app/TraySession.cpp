#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "../config/PortableIni.h"
#include "../explorer/Toolbar.h"
#include "../explorer/TrayAccess.h"
#include "TraySession.h"

using namespace TraySupport;
using namespace TrayIdentity;
using namespace Explorer;

void TraySession::LogError(const std::wstring& s) {
    lastError = s;
    DebugLog::Write(L"ERROR " + s);
    OutputDebugStringW((L"TrayGroups: " + s + L"\n").c_str());
}
std::vector<TrayItem> TraySession::ScanIcons(bool images, HWND exclude) const {
    return TrayPanel::UniqueIcons(Explorer::ReadLocations(recovery.records, images), exclude);
}
std::vector<TrayItem> TraySession::ReadTray(bool includeImages, HWND exclude) {
    auto result = ScanIcons(includeImages, exclude);
    rules.ResolveGroups(result);
    return result;
}
void TraySession::ResolveAndRefine(const std::vector<TrayItem>& previous, std::vector<TrayItem>& current) {
    auto index = rules.ResolveGroups(current);
    if (rules.config.iconMatch != L"path-guid" || rules.bindings.pendingRules.empty())
        return;
    bool changed = false;
    for (size_t n = 0; n < current.size(); ++n) {
        const auto& icon = current[n];
        if (!icon.pending || !icon.addressKnown || !rules.bindings.pendingRules.count(icon.key) ||
            (icon.key.find(L"path|") != 0 && icon.key.find(L"path-class|") != 0))
            continue;
        auto bound = rules.bindings.ruleBindings.find(icon.key);
        if (bound == rules.bindings.ruleBindings.end() || !(bound->second == icon.runtime))
            continue;
        // 只升级上一轮仍能识别的原图标。冷启动时已出现冲突则等待用户选择。
        if (std::none_of(previous.begin(), previous.end(),
                         [&](const TrayItem& old) { return old.key == icon.key && old.addressKnown && SameRuntime(old, icon); }))
            continue;
        auto key = index.Unique(n);
        if (key.empty() || key.find(L"path|") == 0 || key == icon.key || rules.config.assignments.count(key))
            continue;
        auto group = rules.config.assignments.at(icon.key);
        if (!TrayConfig::RefineIconRule(ini, icon.key, key, group)) {
            LogError(L"图标规则发生冲突，无法保存细分规则，请检查配置");
            continue;
        }
        rules.ForgetRule(icon.key);
        rules.config.assignments[key] = group;
        changed                       = true;
    }
    if (changed)
        rules.ResolveGroups(current);
}
// 分组折叠与取消分组。恢复日志负责持久化，本模块决定要处理哪些图标。
bool TraySession::OwnsHidden(const TrayItem& i) const {
    return std::any_of(recovery.records.begin(), recovery.records.end(), [&](const Hidden& h) { return RecoveryMatches(h, i); });
}
bool TraySession::RestoreUnassigned() {
    std::wstring original;
    if (!ImportRecovery(&original))
        return false;
    std::vector<Hidden> keep, restore;
    for (const auto& record : recovery.records) {
        if (record.originalHidden)
            continue;
        auto current = std::find_if(icons.begin(), icons.end(), [&](const TrayItem& item) { return RecoveryMatches(record, item); });
        if (current == icons.end()) {
            if (RuntimeAlive(record.runtime))
                keep.push_back(record);
            continue;
        }
        if (!current->group.empty() && !current->pending) {
            keep.push_back(record);
            continue;
        }
        restore.push_back(record);
    }
    for (auto& pending : RestoreBatch(restore))
        keep.push_back(std::move(pending));
    recovery.records = std::move(keep);
    return WriteRecovery(true, &original);
}
void TraySession::FoldAssigned(bool recoveryLoaded) {
    // 退出/销毁阶段绝不重新折叠；写入恢复日志和看护握手必须发生在实际隐藏之前。
    if (!rules.config.foldIcons || phase != Phase::Running || (!recoveryLoaded && !ImportRecovery()))
        return;
    std::vector<size_t> todo;
    for (size_t n = 0; n < icons.size(); ++n)
        if (TrayPanel::CanFold(icons[n]) && CommandMatches(icons[n]))
            todo.push_back(n);
    if (todo.empty())
        return;
    // 仅在需要折叠时复制一份恢复记录，便于落盘失败时回滚。
    auto& records  = recovery.records;
    auto  previous = records;
    for (size_t n : todo) {
        const auto& item = icons[n];
        if (OwnsHidden(item))
            continue;
        // 同一窗口/编号可能重新注册另一个 GUID，此时只保留已核验的新地址。
        auto  old   = std::find_if(records.begin(), records.end(), [&](const Hidden& h) { return h.runtime == item.runtime; });
        auto& entry = old == records.end() ? records.emplace_back() : *old;
        entry       = {item.toolbar, item.runtime, false, item.path, item.ownerClass, item.callback, item.guid, item.usesGuid};
    }
    if (!WriteRecovery()) {
        records = std::move(previous);
        return;
    }
    if (!EnsureRecoveryGuard())
        return;
    std::vector<RuntimeIdentity> rejected;
    // 落盘和看护握手期间图标可能被重建，重新取得一次整批地址。
    auto before = Explorer::ReadLocations(recovery.records);
    for (size_t n : todo) {
        const auto& item = icons[n];
        auto live     = std::find_if(before.begin(), before.end(),
                                     [&](const TrayItem& candidate) { return !(candidate.state & TBSTATE_HIDDEN) && SameRuntime(item, candidate); });
        bool accepted = live != before.end() && RequestVisibility(*live, true);
        if (DebugLog::enabled)
            DebugLog::Write(L"FOLD process=" + item.process + L" id=" + std::to_wstring(item.id) + L" accepted=" + std::to_wstring(accepted));
        if (!accepted) {
            rejected.push_back(item.runtime);
            LogError(L"此图标不支持折叠，已保留原图标");
        }
    }
    // 同一图标有多个位置时，以任意一处可见为准；恢复日志仍需核对所有位置。
    auto live = Explorer::ReadLocations(recovery.records);
    for (auto& item : icons) {
        bool found = false, visible = false;
        for (const auto& current : live)
            if (current.runtime == item.runtime) {
                found = true;
                visible |= !(current.state & TBSTATE_HIDDEN);
            }
        if (DebugLog::enabled && TrayPanel::CanFold(item))
            DebugLog::Write(L"FOLD verified process=" + item.process + L" id=" + std::to_wstring(item.id) + L" found=" + std::to_wstring(found) +
                            L" hidden=" + std::to_wstring(found && !visible));
        if (found)
            item.state = visible ? item.state & ~TBSTATE_HIDDEN : item.state | TBSTATE_HIDDEN;
    }
    if (rejected.empty())
        return;
    records.erase(std::remove_if(records.begin(), records.end(),
                                 [&](const Hidden& record) {
                                     return std::find(rejected.begin(), rejected.end(), record.runtime) != rejected.end() &&
                                            !RecoveryStillHidden(record, live);
                                 }),
                  records.end());
    WriteRecovery(true);
}
// 点击后有些程序会延迟重新显示图标。中间几次仅查看工具栏状态，
// 旧命令号只用于提示需要重扫，绝不据此直接隐藏或恢复图标。
bool TraySession::NeedsReFoldScan() const {
    for (const auto& icon : icons) {
        if (icon.group.empty() || icon.pending)
            continue;
        DWORD_PTR state = 0;
        if (!(icon.state & TBSTATE_HIDDEN) || !Send(icon.toolbar, TB_GETSTATE, icon.command, 0, state) || state > 0xff || !(state & TBSTATE_HIDDEN))
            return true;
    }
    return false;
}
