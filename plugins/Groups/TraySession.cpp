#include "../../src/common/Win32.h"

#include "../../src/common/DebugLog.h"
#include "Toolbar.h"
#include "TrayAccess.h"
#include "TraySession.h"

using namespace TraySupport;
using namespace TrayIdentity;
using namespace Explorer;

std::vector<TrayItem> TraySession::ScanIcons(bool images, HWND exclude) const {
    return TrayPanel::UniqueIcons(Explorer::ReadLocations(recovery.records, images), exclude);
}
bool TraySession::OwnsHidden(const TrayItem& i) const {
    return std::ranges::any_of(recovery.records, [&](const Hidden& h) { return !h.originalHidden && RecoveryMatches(h, i); });
}
std::vector<TrayItem> TraySession::ReadTray(bool includeImages, HWND exclude) {
    auto result = ScanIcons(includeImages, exclude);
    Match(rules, result);
    return result;
}
void TraySession::Match(Grouping& draft, std::vector<TrayItem>& items) const {
    draft.ResolveGroups(items);
    TrayPanel::ResolveHints(items, draft.config, icons, ExplorerProbe());
}
void TraySession::Refresh(bool restore) {
    // 常驻刷新只扫描元数据。用户打开界面时再取图标副本，减少句柄和内存开销。
    if (refreshing)
        return;
    refreshing = true;
    if (restore)
        RestoreHidden();
    auto current = ScanIcons(false);
    ResolveAndRefine(icons, current);
    // 展开向上箭头时，Explorer 可能暂时查不到已隐藏的 GUID。保留上次同一图标的候选。
    TrayPanel::ResolveHints(current, rules.config, icons, ExplorerProbe());
    icons = std::move(current);
    if (RestoreHidden(RestoreScope::Unassigned))
        FoldAssigned(true);
    refreshing = false;
}
// 仅为可显示的项加载图像。面板绘制完毕后释放临时图像，后台身份保持不变。
TrayPanel::Model TraySession::PreparePanel() {
    auto model = TrayPanel::Build(icons, rules.config);
    for (auto& icon : icons)
        icon.image.Reset();
    std::map<HWND, ToolbarReader> readers;
    std::wstring                  trace;
    for (size_t n = 0; n < icons.size(); ++n) {
        auto&       item = model.icons[n];
        const auto& row  = model.rows[n];
        if (row.Shown() && !item.image)
            readers.try_emplace(item.toolbar, item.toolbar).first->second.LoadImage(item);
        if (row.status == TrayPanel::Status::Candidate)
            TrayPanel::ApplyHint(item, rules.config);
        if (DebugLog::enabled && (item.pending || !item.group.empty() || (item.state & TBSTATE_HIDDEN))) {
            trace +=
                L"\r\n  " + item.process + L" id=" + std::to_wstring(item.id) + (row.Shown() ? L" show=" : L" skip=") + TrayPanel::Reason(row.status);
        }
    }
    DebugLog::Write(L"POPUP native list groups=" + std::to_wstring(model.groups.size()) + L" icons=" + std::to_wstring(model.count) + trace);
    return model;
}
void TraySession::ResolveAndRefine(const std::vector<TrayItem>& previous, std::vector<TrayItem>& current) {
    auto index = rules.ResolveGroups(current);
    if (rules.config.iconMatch != L"path-guid" || rules.bindings.pendingRules.empty())
        return;
    bool changed = false;
    for (size_t n = 0; n < current.size(); ++n) {
        const auto& icon = current[n];
        if (!icon.pending || !icon.addressKnown || !rules.bindings.pendingRules.count(icon.key) ||
            (!icon.key.starts_with(L"path|") && !icon.key.starts_with(L"path-class|")))
            continue;
        auto bound = rules.bindings.ruleBindings.find(icon.key);
        if (bound == rules.bindings.ruleBindings.end() || bound->second != icon.runtime)
            continue;
        // 只升级上一轮仍能识别的原图标。冷启动时已出现冲突则等待用户选择。
        if (std::ranges::none_of(previous, [&](const TrayItem& old) { return old.key == icon.key && old.addressKnown && SameRuntime(old, icon); }))
            continue;
        auto key = index.Unique(n);
        if (key.empty() || key.starts_with(L"path|") || key == icon.key || rules.config.assignments.count(key))
            continue;
        auto group = rules.config.assignments.at(icon.key);
        if (!refine || !refine(profilePath, icon.key, key, group)) {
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
void TraySession::FoldAssigned(bool recoveryLoaded) {
    // 退出/销毁阶段绝不重新折叠；写入恢复日志和看护握手必须发生在实际隐藏之前。
    if (!rules.config.foldIcons || phase != Phase::Running || (!recoveryLoaded && !ImportRecovery()))
        return;
    auto&                        records = recovery.records;
    std::vector<const TrayItem*> todo;
    for (auto& item : icons)
        if (TrayPanel::CanFold(item) && CommandMatches(item))
            todo.push_back(&item);
    if (todo.empty())
        return;
    // 仅在需要折叠时保留回滚副本。同一窗口/编号可能重新注册另一个 GUID。
    auto previous = records;
    for (auto item : todo) {
        auto old = std::ranges::find(records, item->runtime, &Hidden::runtime);
        if (old != records.end() && !old->originalHidden && RecoveryMatches(*old, *item))
            continue;
        auto& entry = old == records.end() ? records.emplace_back() : *old;
        entry       = {item->runtime, false, item->path, item->ownerClass, item->callback, item->guid, item->usesGuid};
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
    for (auto item : todo) {
        auto live =
            std::ranges::find_if(before, [&](auto& candidate) { return !(candidate.state & TBSTATE_HIDDEN) && SameRuntime(*item, candidate); });
        bool accepted = live != before.end() && RequestVisibility(*live, true);
        if (DebugLog::enabled)
            DebugLog::Write(L"FOLD process=" + item->process + L" id=" + std::to_wstring(item->id) + L" accepted=" + std::to_wstring(accepted));
        if (!accepted) {
            rejected.push_back(item->runtime);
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
    auto rejectedVisible = [&](const Hidden& record) {
        return std::ranges::find(rejected, record.runtime) != rejected.end() && !RecoveryStillHidden(record, live);
    };
    if (!rejected.empty() && std::erase_if(records, rejectedVisible))
        WriteRecovery(true);
}
