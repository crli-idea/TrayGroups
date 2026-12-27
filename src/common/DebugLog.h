#pragma once
#include <windows.h>

#include "TraySupport.h"
#include <atomic>
// Bounded, thread-safe UTF-8 diagnostics in the runtime data directory.
namespace DebugLog {
inline std::atomic<bool> enabled{true};
inline SRWLOCK           lock = SRWLOCK_INIT;
inline std::wstring      path;
inline void              Initialize(const std::wstring& directory) {
    path = directory + L"\\TrayGroups.debug.log";
}
#ifdef TG_FEATURE
inline void (WINAPI* hostWrite)(LPCWSTR) = nullptr;
inline void Write(const std::wstring& message) {
    if (hostWrite)
        hostWrite(message.c_str());
}
#else
inline void Write(const std::wstring& message) {
    if (!enabled.load() || path.empty())
        return;
    DWORD savedError = GetLastError();
    AcquireSRWLockExclusive(&lock);
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) && (data.nFileSizeHigh || data.nFileSizeLow >= 1024 * 1024))
        MoveFileExW(path.c_str(), (path + L".1").c_str(), MOVEFILE_REPLACE_EXISTING);
    HANDLE file =
        CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        wchar_t prefix[100];
        swprintf_s(prefix, L"%04u-%02u-%02u %02u:%02u:%02u.%03u pid=%lu tid=%lu ", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                   now.wSecond, now.wMilliseconds, GetCurrentProcessId(), GetCurrentThreadId());
        auto bytes = TraySupport::Utf8(prefix + message + L"\r\n");
        TraySupport::WriteAll(file, bytes.data(), (DWORD)bytes.size());
        CloseHandle(file);
    }
    ReleaseSRWLockExclusive(&lock);
    SetLastError(savedError);
}
#endif
} // namespace DebugLog
