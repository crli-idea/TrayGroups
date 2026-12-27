#pragma once
#include "../common/TraySupport.h"
#include "../common/tg/win32/NativeHandles.h"
#include "UpdateProtocol.h"
namespace Update {
inline NativeHandles::Handle child;
inline DWORD                 childId = 0;
inline bool                  Running() {
    return child && WaitForSingleObject(child, 0) == WAIT_TIMEOUT;
}
#ifdef NATIVE_TEST_BUILD
inline unsigned testRequests = 0;
#endif
inline bool Start(const std::wstring& root) {
#ifdef NATIVE_TEST_BUILD
    ++testRequests;
    return true;
#else
    auto path = root + L"\\update.exe";
    child     = TraySupport::LaunchProcess(path, std::to_wstring(GetCurrentProcessId()), root);
    childId   = child ? GetProcessId(child) : 0;
    return childId != 0;
#endif
}
} // namespace Update
