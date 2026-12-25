#include "../../src/common/Win32.h"

#include "../../src/common/DebugLog.h"
#include "Toolbar.h"
#include "TrayAccess.h"
#include "TraySession.h"

using namespace Explorer;
using namespace TraySupport;
void TraySession::CloseClickOverflow() {
    auto overflow = std::exchange(openedOverflow, nullptr);
    if (!overflow || overflow != FindWindowW(L"NotifyIconOverflowWindow", nullptr))
        return;
    // Esc 只收起，不会在 Explorer 正自行收起时反向打开。
    if (IsWindowVisible(overflow))
        PostMessageW(overflow, WM_KEYDOWN, VK_ESCAPE, 1);
}
// 点击只投递一次，窗口与进程生命周期在派发前再次核验。
bool TraySession::Dispatch(const TrayItem& item, int action, POINT pos) {
    if (!item.runtime.Valid() || !CurrentOwner(item)) {
        LogError(L"图标已重建，请刷新后重试");
        return false;
    }
    AllowSetForegroundWindow(item.runtime.pid);
    bool ok = true;
    for (auto [w, l] : TrayPanel::CallbackSequence(item.id, item.version, action, pos)) {
        if (!PostMessageW(item.owner, item.callback, w, l) && ok) {
            DWORD error = GetLastError();
            ok          = false;
            forwardingFailures++;
            LogError(item.process + (error == ERROR_ACCESS_DENIED ? L" 转发被拒绝，请检查程序权限" : L" 图标消息投递失败") + L" Win32=" +
                     std::to_wstring(error) + L" event=" + std::to_wstring(LOWORD(l)));
        }
    }
    return ok;
}
// 一些旧协议应用在处理任意鼠标事件前都会自行查询原图标坐标。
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
bool TraySession::NeedsClickAnchor(const TrayItem& item, const TrayPanel::Probe& probe) const {
    return phase == Phase::Running && rules.config.foldIcons && recovery.healthy && item.version == 0 && !item.usesGuid && item.addressKnown &&
           (item.state & TBSTATE_HIDDEN) && !item.pending && !item.group.empty() && OwnsHidden(item) && probe.lookup(item.owner, item.id, {}) != S_OK;
}
bool TraySession::PrepareClickAnchor(const TrayItem& item) {
    auto probe = ExplorerProbe();
    if (!NeedsClickAnchor(item, probe))
        return false;
    HWND overflow = FindWindowW(L"NotifyIconOverflowWindow", nullptr);
    if (!overflow || !IsChild(overflow, item.toolbar))
        return false;
    HWND button = OverflowButton(overflow);
    if ((!probe.overflowOpen && !button) || !RequestVisibility(item, false))
        return false;
    if (!IsWindowVisible(overflow) && button && probe.lookup(item.owner, item.id, {}) == S_FALSE) {
        DWORD_PTR result = 0;
        Send(button, BM_CLICK, 0, 0, result);
        if (IsWindowVisible(overflow))
            openedOverflow = overflow;
    }
    return true;
}
TraySession::ClickResult TraySession::SendClick(const TrayItem& identity, int action, POINT pos) {
    // 点击前重找同一生命周期的原图标，沿用它最新的回调和协议版本。
    // 旧协议的三种点击共用位置检查。临时显示前必须重新排除分组冲突。
    bool needsGroup = identity.version == 0 && !identity.usesGuid && OwnsHidden(identity);
    auto current    = needsGroup ? ScanIcons(false) : ReadClickTarget(identity, recovery.records);
    if (needsGroup)
        rules.Preview(current);
    auto match    = TrayPanel::ClickTarget(identity, current);
    bool ok       = false;
    bool valid    = match && CommandMatches(*match);
    bool anchored = valid && needsGroup && PrepareClickAnchor(*match);
    if (anchored) {
        // 显隐操作会让 Explorer 重排工具栏，旧命令编号不能继续使用。
        current = ReadClickTarget(identity, recovery.records);
        match   = TrayPanel::ClickTarget(identity, current);
        valid   = match && CommandMatches(*match);
    }
    if (valid)
        ok = Dispatch(*match, action, pos);
    else
        LogError(L"原图标已退出或回调已变化，请刷新");
    if (DebugLog::enabled)
        DebugLog::Write(L"FORWARD " + identity.process + L" id=" + std::to_wstring(identity.id) + L" action=" + std::to_wstring(action) +
                        L" posted=" + std::to_wstring(ok) + L" target=" + std::to_wstring(match != nullptr) + L" version=" +
                        std::to_wstring(match ? match->version : identity.version) + L" anchor=" + std::to_wstring(anchored));
    return {ok, anchored};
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
