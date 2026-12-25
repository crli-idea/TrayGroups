#pragma once
#include "../common/NativeHandles.h"
#include <optional>
#include <string>

class HangTimer {
    std::optional<ULONGLONG> deadline;

  public:
    static constexpr DWORD DefaultSeconds = 5;
    bool                   Observe(bool timedOut, ULONGLONG started, ULONGLONG finished, DWORD seconds = DefaultSeconds) {
        if (!timedOut) {
            deadline.reset();
            return false;
        }
        if (!deadline)
            deadline = started + seconds * 1000ULL;
        return finished >= *deadline;
    }

    // Let the last probe finish near the deadline instead of waiting another full cycle.
    DWORD Wait(ULONGLONG now, DWORD interval, DWORD timeout) const {
        if (!deadline || now >= *deadline || *deadline - now >= interval + timeout)
            return interval;
        return *deadline - now > timeout ? static_cast<DWORD>(*deadline - now - timeout) : 0;
    }
};

// All probes run on one worker. The host cancels it before changing settings.
class HangWatch {
    NativeHandles::Handle cancel, worker;
    std::wstring          exe, layout;
    bool                  force{};
    DWORD                 hangSeconds = HangTimer::DefaultSeconds;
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
