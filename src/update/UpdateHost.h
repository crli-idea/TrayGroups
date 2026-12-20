#pragma once
#include "UpdateProtocol.h"
#include "../common/AppPaths.h"
#include "../common/NativeHandles.h"
#include "../common/TraySupport.h"

namespace Update {
inline NativeHandles::Handle child;
inline DWORD childId = 0;
inline bool Running() {
    return child && WaitForSingleObject(child, 0) == WAIT_TIMEOUT;
}
#ifdef NATIVE_TEST_BUILD
inline unsigned testRequests = 0;
#endif
// 仅在手动检查时释放内嵌更新器。独立进程可以等待宿主和看护完全退出后替换 EXE。
inline bool Start(const std::wstring &root) {
#ifdef NATIVE_TEST_BUILD
    ++testRequests;
    return true;
#else
    if (Running())
        return true;
    child.Reset();
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(ResourceId), RT_RCDATA);
    HGLOBAL loaded = resource ? LoadResource(nullptr, resource) : nullptr;
    auto bytes = loaded ? LockResource(loaded) : nullptr;
    DWORD size = resource ? SizeofResource(nullptr, resource) : 0;
    if (!bytes || !size || !AppPaths::EnsureData(root))
        return false;
    auto path = AppPaths::Data(root) + L"\\TrayGroups.Update.exe";
    auto tmp = path + L"." + TraySupport::Number(GetTickCount64()) + L".tmp";
    NativeHandles::Handle out(CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                          FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!out)
        return false;
    DWORD written = 0;
    bool ok = WriteFile(out, bytes, size, &written, nullptr) && written == size;
    out.Reset();
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    std::wstring command = L"\"" + path + L"\" " + TraySupport::Number(GetCurrentProcessId());
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        root.c_str(), &startup, &info))
        return false;
    CloseHandle(info.hThread);
    child = info.hProcess;
    childId = info.dwProcessId;
    return true;
#endif
}
} // namespace Update
