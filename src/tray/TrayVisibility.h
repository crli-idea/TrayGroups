#pragma once

// Explorer 命令核验和单个图标的显隐请求。批量调用者提供操作前的同一份快照。
// 在一次面板构建内复用同一工具栏的句柄和缓冲，跨次点击不缓存 Explorer 数据。
class ToolbarReader {
    HWND toolbar;
    NativeHandles::Handle process;
    NativeHandles::RemoteBuffer buffer;
    static HANDLE Open(HWND toolbar) {
        DWORD pid = 0;
        GetWindowThreadProcessId(toolbar, &pid);
        return pid ? OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ, FALSE, pid) : nullptr;
    }

  public:
    explicit ToolbarReader(HWND bar)
        : toolbar(bar), process(Open(bar)), buffer(process, sizeof(TBBUTTON)) {}
    bool Read(const TrayItem &item, TBBUTTON &button, RemoteTrayData &data) const {
        auto memory = buffer.Get();
        DWORD_PTR index = 0, read = 0;
        return memory && toolbar == item.toolbar &&
               Send(toolbar, TB_COMMANDTOINDEX, item.command, 0, index) && index != (DWORD_PTR)-1 &&
               Send(toolbar, TB_GETBUTTON, index, (LPARAM)memory, read) && read &&
               ReadMemory(process, (ULONG_PTR)memory, button) && button.idCommand == item.command &&
               button.dwData && ReadMemory(process, button.dwData, data) &&
               (HWND)data.owner == item.owner && data.id == item.id &&
               data.callback == item.callback;
    }
    bool LoadImage(TrayItem &item) const {
        TBBUTTON button{};
        RemoteTrayData data{};
        DWORD pid = 0;
        if (!Read(item, button, data) || !data.icon ||
            !GetWindowThreadProcessId(item.owner, &pid) || pid != item.runtime.pid)
            return false;
        item.image = CopyIcon((HICON)data.icon);
        return item.image != nullptr;
    }
};
static bool CommandMatches(const TrayItem &item) {
    TBBUTTON button{};
    RemoteTrayData data{};
    if (!item.runtime.Valid() || !ToolbarReader(item.toolbar).Read(item, button, data))
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(item.owner, &pid);
    NativeHandles::Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    return process &&
           RuntimeIdentity{pid, ProcessStart(process), item.owner, item.id} == item.runtime;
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
