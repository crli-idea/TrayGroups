#pragma once
// 测试进程用来模拟原应用主动显示和隐藏图标。
static bool NativeVisibility(const TrayItem &item, bool hide) {
    for (auto &live : Explorer::ReadLocations(app.tray.recovery.records)) {
        if (!(live.runtime == item.runtime))
            continue;
        // 独立操作时，隐藏图标的地址可能只能从调用者刚核验的记录取得。
        if (!live.addressKnown && item.addressKnown && (live.state & TBSTATE_HIDDEN)) {
            live.guid = item.guid;
            live.usesGuid = item.usesGuid;
            live.addressKnown = true;
        }
        if (SameRuntime(item, live))
            return RequestVisibility(live, hide);
    }
    return false;
}

static bool VisibleAtRuntime(const RuntimeIdentity &runtime) {
    for (const auto &item : Explorer::ReadLocations(app.tray.recovery.records))
        if (item.runtime == runtime && !(item.state & TBSTATE_HIDDEN))
            return true;
    return false;
}
