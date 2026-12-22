#pragma once
// 托盘回调、右键菜单的临时显示以及操作后的折叠检查。
static bool Dispatch(const TrayItem& item, int action, POINT pos) {
    if (!IsWindow(item.owner)) {
        LogError(L"程序图标已重建，请刷新后重试");
        return false;
    }
    if (item.runtime.Valid() && !CurrentOwner(item)) {
        LogError(L"图标已重建，请刷新后重试");
        return false;
    }
    AllowSetForegroundWindow(item.runtime.Valid() ? item.runtime.pid : WindowPid(item.owner));
    bool ok = true;
    for (auto [w, l] : CallbackSequence(item.id, item.version, action, pos)) {
        if (!PostMessageW(item.owner, item.callback, w, l) && ok) {
            DWORD error = GetLastError();
            ok          = false;
            app.forwardingFailures++;
            LogError(item.process + (error == ERROR_ACCESS_DENIED ? L" 转发被拒绝，请检查程序权限" : L" 图标消息投递失败") + L" Win32=" +
                     Number(error) + L" event=" + Number(LOWORD(l)));
        }
    }
    return ok;
}
// 一些旧协议应用会自行查询原图标坐标，查到折叠箭头的位置就直接忽略右键。
// 只借用本程序折叠的图标。恢复记录保留到正常退出，转发后由原有定时器重新折叠。
static HWND OverflowButton(HWND overflow) {
    HWND  bar      = FindWindowW(L"Shell_TrayWnd", nullptr);
    HWND  notify   = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr);
    HWND  button   = GetDlgItem(notify, 1502);
    DWORD shellPid = WindowPid(overflow), buttonPid = WindowPid(button);
    return bar && notify && shellPid && shellPid == buttonPid && ClassOf(button) == L"Button" && IsWindowVisible(button) && IsWindowEnabled(button)
               ? button
               : nullptr;
}
static void CloseMenuOverflow() {
    auto window = std::exchange(app.openedOverflow, nullptr);
    if (!window || window != FindWindowW(L"NotifyIconOverflowWindow", nullptr))
        return;
    // Esc 只收起，不会在 Explorer 正自行收起时反向打开。
    if (IsWindowVisible(window))
        PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 1);
}
static bool PrepareMenuAnchor(const TrayItem& item) {
    if (!app.window || !app.rules.config.foldIcons || !app.lifecycle.CanFold() || item.version != 0 || item.usesGuid || !item.addressKnown ||
        !(item.state & TBSTATE_HIDDEN) || item.pending || item.group.empty() || !OwnsHidden(item))
        return false;
    HWND overflow = FindWindowW(L"NotifyIconOverflowWindow", nullptr);
    if (!overflow || !IsChild(overflow, item.toolbar))
        return false;
    auto probe  = ExplorerProbe();
    HWND button = OverflowButton(overflow);
    if ((!probe.overflowOpen && !button) || probe.lookup(item.owner, item.id, {}) == S_OK || !RequestVisibility(item, false))
        return false;
    if (!IsWindowVisible(overflow) && button && probe.lookup(item.owner, item.id, {}) == S_FALSE) {
        DWORD_PTR result = 0;
        Send(button, BM_CLICK, 0, 0, result);
        if (IsWindowVisible(overflow))
            app.openedOverflow = overflow;
    }
    return true;
}
// 命令号只用于定位。生命周期、路径、窗口类、GUID 和回调仍以现场读取结果核对。
static std::vector<TrayItem> ReadClickTarget(const TrayItem& identity) {
    TBBUTTON       button{};
    RemoteTrayData data{};
    if (identity.runtime.Valid() && ToolbarReader(identity.toolbar).Read(identity, button, data)) {
        std::vector<TrayItem> current;
        DWORD                 pid = TraySupport::WindowPid(identity.owner);
        TrayScanContext       scan{current, false};
        current.push_back(scan.DescribeButton(identity.toolbar, button, data, pid));
        ResolveTrayGuids(current);
        if (TrayPanel::ClickTarget(identity, current))
            return current;
    }
    return TrayPanel::UniqueIcons(ReadTrayLocations(false, &identity));
}
static bool Forward(const TrayItem& identity, int action, POINT pos) {
    // 点击前重找同一生命周期的原图标，沿用它最新的回调和协议版本。
    // 旧协议右键临时显示之前仍要全量判定分组冲突，其他点击只读目标图标。
    bool needsGroup = action == 2 && identity.version == 0 && !identity.usesGuid && OwnsHidden(identity);
    auto current    = needsGroup ? ScanIcons(false) : ReadClickTarget(identity);
    if (needsGroup)
        app.rules.Preview(current);
    auto match    = TrayPanel::ClickTarget(identity, current);
    bool ok       = false;
    bool valid    = match && CommandMatches(*match);
    bool anchored = valid && action == 2 && PrepareMenuAnchor(*match);
    if (anchored) {
        // 显隐操作会让 Explorer 重排工具栏，旧命令编号不能继续使用。
        current = ReadClickTarget(identity);
        match   = TrayPanel::ClickTarget(identity, current);
        valid   = match && CommandMatches(*match);
    }
    if (valid)
        ok = Dispatch(*match, action, pos);
    else
        LogError(L"原图标已退出或回调已变化，请刷新");
    if (ok && app.rules.config.foldIcons && app.window) {
        app.refoldAttempts = ReFoldChecks;
        if (!SetTimer(app.window, ReFoldTimer, app.openedOverflow ? 80 : 250, nullptr)) {
            CloseMenuOverflow();
            Refresh();
        }
    } else if (anchored) {
        CloseMenuOverflow();
        Refresh();
    }
    if (DebugLog::enabled)
        DebugLog::Write(L"FORWARD " + identity.process + L" id=" + Number(identity.id) + L" action=" + Number(action) + L" posted=" + Number(ok) +
                        L" target=" + Number(match != nullptr) + L" version=" + Number(match ? match->version : identity.version) + L" anchor=" +
                        Number(anchored));
    return ok;
}
static void CheckAfterClick(HWND h) {
    if (app.refoldAttempts <= 0)
        return;
    if (app.openedOverflow) {
        CloseMenuOverflow();
        SetTimer(h, ReFoldTimer, 250, nullptr);
    }
    // 首次收回借给菜单的图标，最后一次核对重建、迁移或换了命令号的图标。
    if (!app.panel.window && !app.sheet.window && (app.refoldAttempts == ReFoldChecks || app.refoldAttempts == 1 || NeedsReFoldScan()))
        Refresh();
    if (--app.refoldAttempts <= 0)
        KillTimer(h, ReFoldTimer);
}
