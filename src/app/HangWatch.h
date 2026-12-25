#pragma once
#include "../common/NativeHandles.h"
#include <string>

// All probes run on one worker. The host cancels it before changing settings.
class HangWatch {
    NativeHandles::Handle cancel, worker;
    std::wstring          exe, layout;
    bool                  force{};
    ULONGLONG             lastAttempt{}, previousAttempt{};
    static DWORD WINAPI   Run(void* context);
    bool                  Recover(HWND window, HANDLE process);

  public:
    ~HangWatch() { Stop(); }
    void Configure(const std::wstring& text);
    void Stop();
    bool Active() const { return !!worker; }
    bool Configured() const { return !exe.empty(); }
};
