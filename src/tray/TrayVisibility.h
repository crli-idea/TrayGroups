#pragma once

// Explorer 命令核验和单个图标的显隐请求。批量调用者提供操作前的同一份快照。
static bool CommandMatches(const TrayItem &item) {
    DWORD pid = 0;
    GetWindowThreadProcessId(item.toolbar, &pid);
    NativeHandles::Handle process(OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ, FALSE, pid));
    if (!process)
        return false;
    NativeHandles::RemoteBuffer buffer(process, 4096);
    void *memory = buffer.Get();
    DWORD_PTR index = 0, read = 0;
    TBBUTTON button = {};
    RemoteTrayData data = {};
    bool ok = memory && Send(item.toolbar, TB_COMMANDTOINDEX, item.command, 0, index) &&
              index != (DWORD_PTR)-1 &&
              Send(item.toolbar, TB_GETBUTTON, index, (LPARAM)memory, read) && read &&
              ReadMemory(process, (ULONG_PTR)memory, button) && button.idCommand == item.command &&
              button.dwData && ReadMemory(process, button.dwData, data) &&
              (HWND)data.owner == item.owner && data.id == item.id &&
              data.callback == item.callback;
    if (ok) {
        DWORD ownerPid = 0;
        GetWindowThreadProcessId(item.owner, &ownerPid);
        NativeHandles::Handle ownerProcess(
            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ownerPid));
        uint64_t started = ownerProcess ? ProcessStart(ownerProcess) : 0;
        RuntimeIdentity live = {ownerPid, started, item.owner, item.id};
        ok = item.runtime.Valid() && live == item.runtime;
    }
    return ok;
}

static TrayPanel::Probe ExplorerProbe() {
    return {IsWindowVisible(FindWindowW(L"NotifyIconOverflowWindow", nullptr)) != FALSE,
            [](HWND owner, UINT id, const GUID &guid) {
                NOTIFYICONIDENTIFIER address = {sizeof(address), owner, id, guid};
                RECT rect = {};
                return Shell_NotifyIconGetRect(&address, &rect);
            },
            CommandMatches};
}

// 同一批内工具栏也可能重排。每次写入前都重新核验命令、回调和进程生命周期。
static bool RequestVisibility(const TrayItem &item, bool hide) {
    if (!item.addressKnown || !CommandMatches(item))
        return false;
    NOTIFYICONDATAW icon = {};
    icon.cbSize = sizeof(icon);
    icon.hWnd = item.owner;
    icon.uID = item.id;
    icon.uFlags = NIF_STATE;
    if (item.usesGuid) {
        icon.uFlags |= NIF_GUID;
        icon.guidItem = item.guid;
    }
    icon.dwStateMask = NIS_HIDDEN;
    icon.dwState = hide ? NIS_HIDDEN : 0;
    return Shell_NotifyIconW(NIM_MODIFY, &icon) != FALSE;
}
static bool NativeVisibility(const TrayItem &item, bool hide) {
    for (auto &live : ReadTrayLocations()) {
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

#ifdef NATIVE_TEST_BUILD
static bool VisibleAtRuntime(const RuntimeIdentity &runtime) {
    for (const auto &item : ReadTrayLocations())
        if (item.runtime == runtime && !(item.state & TBSTATE_HIDDEN))
            return true;
    return false;
}
#endif
