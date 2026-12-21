#pragma once

// 分组折叠与取消分组。恢复日志负责持久化，本模块决定要处理哪些图标。
static bool OwnsHidden(const TrayItem &i) {
    return std::any_of(hidden.begin(), hidden.end(),
                       [&](const Hidden &h) { return RecoveryMatches(h, i); });
}
static bool RestoreUnassigned() {
    std::wstring original;
    if (!ImportRecovery(&original))
        return false;
    std::vector<Hidden> keep, restore;
    for (const auto &record : hidden) {
        if (record.originalHidden)
            continue;
        auto current = std::find_if(items.begin(), items.end(), [&](const TrayItem &item) {
            return RecoveryMatches(record, item);
        });
        if (current == items.end()) {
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
    for (auto &pending : RestoreBatch(restore))
        keep.push_back(std::move(pending));
    hidden = std::move(keep);
    return WriteRecovery(true, &original);
}
static void FoldAssigned(bool recoveryLoaded = false) {
    // 退出/销毁阶段绝不重新折叠；写入恢复日志和看护握手必须发生在实际隐藏之前。
    if (!settingsConfig.foldIcons || !lifecycle.CanFold() || (!recoveryLoaded && !ImportRecovery()))
        return;
    std::vector<size_t> todo;
    for (size_t n = 0; n < items.size(); ++n)
        if (TrayPanel::CanFold(items[n]) && CommandMatches(items[n]))
            todo.push_back(n);
    if (todo.empty())
        return;

    // 仅在需要折叠时复制一份恢复记录，便于落盘失败时回滚。
    const auto previous = hidden;
    for (size_t n : todo) {
        const auto &item = items[n];
        // Applications can reveal their icon again after a click or state update.
        // Reapply the fold even when this runtime already has a recovery record.
        if (!OwnsHidden(item)) {
            // 同一窗口/编号可以重新注册另一个 GUID；当前已确认可见时，不能沿用旧地址。
            hidden.erase(std::remove_if(
                             hidden.begin(), hidden.end(),
                             [&](const Hidden &record) { return record.runtime == item.runtime; }),
                         hidden.end());
            Hidden record = {item.toolbar, item.owner, item.id, item.command, item.runtime};
            record.path = item.path;
            record.ownerClass = item.ownerClass;
            record.callback = item.callback;
            record.guid = item.guid;
            record.usesGuid = item.usesGuid;
            hidden.push_back(std::move(record));
        }
    }
    if (!WriteRecovery()) {
        hidden = previous;
        return;
    }
    if (!EnsureRecoveryGuard())
        return;
    std::vector<RuntimeIdentity> rejected;
    // 落盘和看护握手期间图标可能被重建，重新取得一次整批地址。
    auto before = ReadTrayLocations();
    for (size_t n : todo) {
        const auto &item = items[n];
        auto live = std::find_if(before.begin(), before.end(), [&](const TrayItem &candidate) {
            return !(candidate.state & TBSTATE_HIDDEN) && SameRuntime(item, candidate);
        });
        bool accepted = live != before.end() && RequestVisibility(*live, true);
        if (DebugLog::enabled)
            DebugLog::Write(L"FOLD process=" + item.process + L" id=" + Number(item.id) +
                            L" accepted=" + Number(accepted));
        if (!accepted) {
            rejected.push_back(item.runtime);
            LogError(L"此图标不支持折叠，已保留原图标");
        }
    }
    FreeItems(before);
    // 以 Explorer 再次枚举的实际状态为准。
    {
        auto live = ReadTrayLocations();
        for (auto &item : items) {
            bool found = false, visible = false;
            for (const auto &current : live)
                if (current.runtime == item.runtime) {
                    found = true;
                    if (!(current.state & TBSTATE_HIDDEN))
                        visible = true;
                }
            if (DebugLog::enabled && TrayPanel::CanFold(item))
                DebugLog::Write(L"FOLD verified process=" + item.process + L" id=" +
                                Number(item.id) + L" found=" + Number(found) + L" hidden=" +
                                Number(found && !visible));
            if (found) {
                if (visible)
                    item.state &= ~TBSTATE_HIDDEN;
                else
                    item.state |= TBSTATE_HIDDEN;
            }
        }
        hidden.erase(std::remove_if(hidden.begin(), hidden.end(),
                                    [&](const Hidden &record) {
                                        return std::find(rejected.begin(), rejected.end(),
                                                         record.runtime) != rejected.end() &&
                                               !RecoveryStillHidden(record, live);
                                    }),
                     hidden.end());
        FreeItems(live);
    }
    // 成功的隐藏请求在执行前已落盘，仅在拒绝导致记录变化时重写。
    if (!rejected.empty())
        WriteRecovery(true);
}

// 点击后有些程序会延迟重新显示图标。中间几次仅查看工具栏状态，
// 旧命令号只用于提示需要重扫，绝不据此直接隐藏或恢复图标。
static bool NeedsReFoldScan() {
    for (const auto &icon : items) {
        if (icon.group.empty() || icon.pending)
            continue;
        DWORD_PTR state = 0;
        if (!(icon.state & TBSTATE_HIDDEN) ||
            !Send(icon.toolbar, TB_GETSTATE, icon.command, 0, state) || state > 0xff ||
            !(state & TBSTATE_HIDDEN))
            return true;
    }
    return false;
}
