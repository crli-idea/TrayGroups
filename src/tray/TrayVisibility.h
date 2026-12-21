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

// Explorer 有时漏报已重新显示的普通图标。先排除快照冲突，再向 Shell 直接查询
// 窗口和编号。只判断地址是否有效，不使用矩形位置，也不猜测 GUID。
static bool VerifyWindowAddress(const TrayItem &item, const TrayGuid::Snapshot &snapshot,
                                const std::vector<Hidden> &journal, const TrayPanel::Probe &probe) {
    if (!snapshot.Ok() || item.addressKnown || item.usesGuid || (item.state & TBSTATE_HIDDEN) ||
        !item.runtime.Valid() || item.runtime.owner != item.owner || item.runtime.id != item.id ||
        !item.callback || item.path.empty() || item.ownerClass.empty())
        return false;
    for (const auto &record : snapshot.records)
        if (record.owner == item.owner && record.id == item.id)
            return false; // 有记录但核验失败，不能退回普通地址。
    for (const auto &record : journal) {
        if (record.owner != item.owner || record.id != item.id)
            continue;
        if (record.originalHidden || record.usesGuid || !record.callback || record.path.empty() ||
            record.ownerClass.empty() || !RecoveryMatches(record, item))
            return false;
    }
    HRESULT result = probe.lookup(item.owner, item.id, {});
    // 收起的溢出区可返回 S_FALSE，地址仍由 Shell 识别。
    return (result == S_OK || result == S_FALSE) && probe.commandMatches(item);
}
#ifdef NATIVE_TEST_BUILD
static RuntimeIdentity testMissingRegistration;
#endif
static void ResolveTrayGuids(std::vector<TrayItem> &list) {
    if (list.empty())
        return;
    auto snapshot = TrayGuid::ReadSnapshot();
#ifdef NATIVE_TEST_BUILD
    if (testMissingRegistration.Valid() && testMissingRegistration.pid == GetCurrentProcessId()) {
        auto &records = snapshot.records;
        records.erase(std::remove_if(records.begin(), records.end(),
                                     [](const auto &r) {
                                         return r.owner == testMissingRegistration.owner &&
                                                r.id == testMissingRegistration.id;
                                     }),
                      records.end());
    }
#endif
    auto probe = ExplorerProbe();
    for (auto &item : list) {
        item.addressKnown = TrayGuid::FindLiveAddress(snapshot, item.owner, item.id, item.path,
                                                      item.guid, item.usesGuid);
        if (item.addressKnown)
            continue;
        if (!(item.state & TBSTATE_HIDDEN)) {
            item.addressKnown = VerifyWindowAddress(item, snapshot, hidden, probe);
            if (item.addressKnown && DebugLog::enabled)
                DebugLog::Write(L"ADDRESS source=shell-window-id process=" + item.process +
                                L" id=" + Number(item.id));
            continue;
        }
        // 原本就隐藏的图标不能通过普通地址推断所有权，仍只允许同一生命周期的恢复记录。
        for (const auto &record : hidden)
            if (RecoveryMatches(record, item)) {
                item.usesGuid = record.usesGuid;
                item.guid = record.guid;
                item.addressKnown = true;
                break;
            }
    }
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
