#pragma once
#include <windows.h>

#include "../../src/common/tg/win32/NativeHandles.h"
#include <cstdint>
#include <string>
// Explorer 可能将 HWND 零扩展，CreateWindow 返回符号扩展值。只统一窗口句柄，
// 不截断远程指针，也不接受高位异常的值作为另一个窗口的别名。
inline HWND TrayOwner(uint64_t value) {
    return value <= MAXDWORD ? (HWND)(LONG_PTR)(LONG)value : (HWND)(ULONG_PTR)value;
}
// 持久分组规则与运行时身份分开：PID、进程启动时间、窗口及编号只用于本次生命周期核验。
// TrayItem::image 按值复制时复制图标，移动时转移所有权，析构自动释放。
struct RuntimeIdentity {
    DWORD    pid                                      = 0;
    uint64_t started                                  = 0;
    HWND     owner                                    = nullptr;
    UINT     id                                       = 0;
    bool     operator==(const RuntimeIdentity&) const = default;
    bool     Valid() const { return pid && started && owner; }
};
struct TrayItem {
    HWND                toolbar = nullptr, owner = nullptr;
    UINT                id = 0, callback = 0, version = 0;
    int                 command = 0;
    BYTE                state   = 0;
    std::wstring        process, path, tip, key, group, ownerClass;
    NativeHandles::Icon image;
    RuntimeIdentity     runtime;
    GUID                guid         = {};
    bool                usesGuid     = false;
    bool                addressKnown = false; // COM、Shell 直接查询或已落盘的隐藏记录确认了寻址方式。
    bool                pending      = false;
    std::wstring        matchStatus;
    std::wstring        panelHint; // 同一运行期内的显示候选，不能作为匹配或恢复地址。
    bool                HasCallback() const { return runtime.Valid() && runtime.owner == owner && runtime.id == id && !path.empty() && callback; }
};
// 恢复身份以 runtime 为准。工具栏命令会变化，恢复前必须从当前快照重新获取。
struct Hidden {
    RuntimeIdentity runtime;
    bool            originalHidden = false;
    std::wstring    path, ownerClass;
    UINT            callback = 0;
    GUID            guid     = {};
    bool            usesGuid = false;
};
