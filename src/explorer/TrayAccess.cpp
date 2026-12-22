#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "Toolbar.h"
#include "TrayAccess.h"
#include <psapi.h>

namespace Explorer {
using namespace TraySupport;
using TrayIdentity::RecoveryMatches;
#ifndef NATIVE_TEST_BUILD
constexpr bool testingOwnIcons = false;
#endif
std::wstring ClassOf(HWND w) {
    wchar_t c[128] = {};
    GetClassNameW(w, c, 128);
    return c;
}

static std::wstring OwnerClass(HWND owner, DWORD pid) {
    std::wstring cls = ClassOf(owner);
    if (Lower(cls).find(L"atl:") != 0)
        return cls;
    auto                  address = wcstoull(cls.c_str() + 4, nullptr, 16);
    NativeHandles::Handle process(OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid));
    wchar_t               file[32768];
    auto                  size = process ? GetMappedFileNameW(process, (void*)address, file, std::size(file)) : 0;
    if (size)
        return L"atl@" + FileName(std::wstring(file, size));
    return L"atl";
}
bool Send(HWND h, UINT msg, WPARAM w, LPARAM l, DWORD_PTR& result) {
    return SendMessageTimeoutW(h, msg, w, l, SMTO_ABORTIFHUNG | SMTO_BLOCK, 300, &result) != 0;
}
// 缓存只在一次扫描内有效，不能跨扫描复用进程或窗口身份。
struct TrayProcessInfo {
    std::wstring path;
    uint64_t     started = 0;
};
struct TrayScanContext {
    std::vector<TrayItem>&           items;
    bool                             includeImages;
    std::map<DWORD, TrayProcessInfo> processes;
    std::map<HWND, std::wstring>     classes;
    const TrayItem*                  target = nullptr;
    TrayItem                         DescribeButton(HWND toolbar, const TBBUTTON& button, const RemoteTrayData& data, DWORD ownerPid) {
        auto [process, fresh] = processes.try_emplace(ownerPid);
        if (fresh) {
            auto handle     = QueryProcess(ownerPid);
            process->second = {ProcessPath(handle), ProcessStart(handle)};
        }
        const auto& owner = process->second;
        TrayItem    item{toolbar, data.Owner(), data.id, data.callback, data.version, button.idCommand, button.fsState};
        item.path         = owner.path;
        size_t slash      = item.path.find_last_of(L"\\/");
        item.process      = item.path.empty() ? L"PID " + Number(ownerPid) : item.path.substr(slash == std::wstring::npos ? 0 : slash + 1);
        auto [cls, first] = classes.try_emplace(item.owner);
        if (first)
            cls->second = OwnerClass(item.owner, ownerPid);
        item.ownerClass = cls->second;
        item.runtime    = {ownerPid, owner.started, item.owner, item.id};
        return item;
    }
};
static void ReadToolbar(HWND toolbar, TrayScanContext& scan) {
    DWORD_PTR count = 0;
    if (!Send(toolbar, TB_BUTTONCOUNT, 0, 0, count) || !count || count >= 512)
        return;
    ToolbarReader reader(toolbar);
    for (DWORD_PTR index = 0; index < count; ++index) {
        TBBUTTON       button{};
        RemoteTrayData data{};
        if (!reader.ReadAt(index, button, data) || !IsWindow(data.Owner()))
            continue;
        if (scan.target && (scan.target->owner != data.Owner() || scan.target->id != data.id))
            continue;
        auto pid = WindowPid(data.Owner());
        if (!testingOwnIcons && pid == GetCurrentProcessId())
            continue;
        auto item = scan.DescribeButton(toolbar, button, data, pid);
        if (!scan.target)
            item.tip = reader.Tip(item.command);
        if (scan.includeImages && data.icon)
            item.image = CopyIcon((HICON)data.icon);
        scan.items.push_back(std::move(item));
    }
}
bool CurrentOwner(const TrayItem& item) {
    auto pid = WindowPid(item.owner);
    return pid && pid == item.runtime.pid && item.owner == item.runtime.owner && item.id == item.runtime.id &&
           ProcessStart(QueryProcess(pid)) == item.runtime.started;
}
static BOOL CALLBACK ReadChild(HWND h, LPARAM p) {
    if (ClassOf(h) == L"ToolbarWindow32")
        ReadToolbar(h, *(TrayScanContext*)p);
    return TRUE;
}
static BOOL CALLBACK ReadRoot(HWND h, LPARAM p) {
    auto c = ClassOf(h);
    if (c == L"Shell_TrayWnd" || c == L"NotifyIconOverflowWindow" || c == L"Shell_SecondaryTrayWnd")
        EnumChildWindows(h, ReadChild, p);
    return TRUE;
}

#ifdef NATIVE_TEST_BUILD
std::vector<TrayItem> ScanTestToolbar(HWND toolbar, bool images, const TrayItem* target) {
    std::vector<TrayItem> items;
    TrayScanContext       scan{items, images, {}, {}, target};
    ReadToolbar(toolbar, scan);
    return items;
}
#endif
// Explorer 命令核验和单个图标的显隐请求。批量调用者提供操作前的同一份快照。
bool CommandMatches(const TrayItem& item) {
    TBBUTTON       button{};
    RemoteTrayData data{};
    return item.runtime.Valid() && ToolbarReader(item.toolbar).Read(item, button, data) && CurrentOwner(item);
}

TrayPanel::Probe ExplorerProbe() {
    return {IsWindowVisible(FindWindowW(L"NotifyIconOverflowWindow", nullptr)) != FALSE,
            [](HWND owner, UINT id, const GUID& guid) {
                NOTIFYICONIDENTIFIER address = {sizeof(address), owner, id, guid};
                RECT                 rect    = {};
                return Shell_NotifyIconGetRect(&address, &rect);
            },
            CommandMatches};
}
// Explorer 有时漏报已重新显示的普通图标。先排除快照冲突，再向 Shell 直接查询
// 窗口和编号。只判断地址是否有效，不使用矩形位置，也不猜测 GUID。
bool VerifyWindowAddress(const TrayItem& item, const TrayGuid::Snapshot& snapshot, const std::vector<Hidden>& journal,
                         const TrayPanel::Probe& probe) {
    if (!snapshot.Ok() || item.addressKnown || item.usesGuid || (item.state & TBSTATE_HIDDEN) || !item.runtime.Valid() ||
        item.runtime.owner != item.owner || item.runtime.id != item.id || !item.callback || item.path.empty() || item.ownerClass.empty())
        return false;
    for (const auto& record : snapshot.records)
        if (record.owner == item.owner && record.id == item.id)
            return false; // 有记录但核验失败，不能退回普通地址。
    for (const auto& record : journal) {
        if (record.runtime.owner != item.owner || record.runtime.id != item.id)
            continue;
        if (record.originalHidden || record.usesGuid || !record.callback || record.path.empty() || record.ownerClass.empty() ||
            !RecoveryMatches(record, item))
            return false;
    }
    HRESULT result = probe.lookup(item.owner, item.id, {});
    // 收起的溢出区可返回 S_FALSE，地址仍由 Shell 识别。
    return (result == S_OK || result == S_FALSE) && probe.commandMatches(item);
}
static void ResolveTrayGuids(std::vector<TrayItem>& list, const std::vector<Hidden>& journal) {
    if (list.empty())
        return;
    auto snapshot = TrayGuid::ReadSnapshot();
#ifdef NATIVE_TEST_BUILD
    if (testMissingRegistration.Valid() && testMissingRegistration.pid == GetCurrentProcessId()) {
        auto& records = snapshot.records;
        records.erase(std::remove_if(records.begin(), records.end(),
                                     [](const auto& r) { return r.owner == testMissingRegistration.owner && r.id == testMissingRegistration.id; }),
                      records.end());
    }
#endif
    auto probe = ExplorerProbe();
    for (auto& item : list) {
        item.addressKnown = TrayGuid::FindLiveAddress(snapshot, item.owner, item.id, item.path, item.guid, item.usesGuid);
        if (item.addressKnown)
            continue;
        if (!(item.state & TBSTATE_HIDDEN)) {
            item.addressKnown = VerifyWindowAddress(item, snapshot, journal, probe);
            if (item.addressKnown && DebugLog::enabled)
                DebugLog::Write(L"ADDRESS source=shell-window-id process=" + item.process + L" id=" + Number(item.id));
            continue;
        }
        // 原本就隐藏的图标不能通过普通地址推断所有权，仍只允许同一生命周期的恢复记录。
        for (const auto& record : journal)
            if (RecoveryMatches(record, item)) {
                item.usesGuid     = record.usesGuid;
                item.guid         = record.guid;
                item.addressKnown = true;
                break;
            }
    }
}
// 同一批内工具栏也可能重排。每次写入前都重新核验命令、回调和进程生命周期。
bool RequestVisibility(const TrayItem& item, bool hide) {
    if (!item.addressKnown || !CommandMatches(item))
        return false;
    NOTIFYICONDATAW icon{sizeof(icon), item.owner, item.id, NIF_STATE};
    if (item.usesGuid) {
        icon.uFlags |= NIF_GUID;
        icon.guidItem = item.guid;
    }
    icon.dwStateMask = NIS_HIDDEN;
    icon.dwState     = hide ? NIS_HIDDEN : 0;
    return Shell_NotifyIconW(NIM_MODIFY, &icon) != FALSE;
}
std::vector<TrayItem> ReadLocations(const std::vector<Hidden>& journal, bool includeImages, const TrayItem* target) {
    // 恢复核验需要保留同一图标的所有工具栏位置。
    std::vector<TrayItem> result;
    TrayScanContext       scan{result, includeImages, {}, {}, target};
    EnumWindows(ReadRoot, (LPARAM)&scan);
    ResolveTrayGuids(result, journal);
    return result;
}
// 命令号只用于定位。生命周期、路径、窗口类、GUID 和回调仍以现场读取结果核对。
std::vector<TrayItem> ReadClickTarget(const TrayItem& identity, const std::vector<Hidden>& journal) {
    TBBUTTON       button{};
    RemoteTrayData data{};
    if (identity.runtime.Valid() && ToolbarReader(identity.toolbar).Read(identity, button, data)) {
        std::vector<TrayItem> current;
        DWORD                 pid = TraySupport::WindowPid(identity.owner);
        TrayScanContext       scan{current, false};
        current.push_back(scan.DescribeButton(identity.toolbar, button, data, pid));
        ResolveTrayGuids(current, journal);
        if (TrayPanel::ClickTarget(identity, current))
            return current;
    }
    return TrayPanel::UniqueIcons(ReadLocations(journal, false, &identity));
}
} // namespace Explorer
