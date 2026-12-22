#pragma once
#include "UpdateProtocol.h"
#include "../common/AppPaths.h"
#include "../common/NativeHandles.h"
#include "../common/TraySupport.h"
namespace Update {
inline NativeHandles::Handle child;
inline DWORD childId = 0;
inline bool Running() { return child && WaitForSingleObject(child, 0) == WAIT_TIMEOUT; }
#ifdef NATIVE_TEST_BUILD
inline unsigned testRequests = 0;
#endif
// 仅在手动检查时释放内嵌更新器。独立进程可以等待宿主和看护完全退出后替换 EXE。
inline bool Start(const std::wstring &root) {
#ifdef NATIVE_TEST_BUILD
    ++testRequests;
    return true;
#else
    if (Running()) return true;
    child.Reset();
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(ResourceId), RT_RCDATA);
    HGLOBAL loaded = resource ? LoadResource(nullptr, resource) : nullptr;
    auto bytes = loaded ? LockResource(loaded) : nullptr;
    DWORD size = resource ? SizeofResource(nullptr, resource) : 0;
    if (!bytes || !size || !AppPaths::EnsureData(root)) return false;
    auto path = AppPaths::Data(root) + L"\\TrayGroups.Update.exe";
    auto tmp = path + L"." + TraySupport::Number(GetTickCount64()) + L".tmp";
    NativeHandles::Handle out(CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!out) return false;
    bool ok = TraySupport::WriteAll(out, bytes, size);
    out.Reset();
    if (!ok || !TraySupport::ReplaceFileAtomically(tmp, path)) { DeleteFileW(tmp.c_str()); return false; }
    child = TraySupport::LaunchProcess(path, TraySupport::Number(GetCurrentProcessId()), root); childId = child ? GetProcessId(child) : 0;
    return childId != 0;
#endif
}
} // namespace Update
