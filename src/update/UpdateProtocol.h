#pragma once
#include <windows.h>
namespace Update {
// 宿主只接受仍在运行的本次更新进程的请求。1 表示当前没有恢复看护。
inline constexpr UINT    RequestExit = WM_APP + 42;
inline constexpr DWORD   NoGuard     = 1;
inline constexpr wchar_t Ready[]     = L"TrayGroups.Ready";
inline constexpr wchar_t HostClass[] = L"Crli.TrayGroups.Native";
} // namespace Update
