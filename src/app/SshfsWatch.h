#pragma once
#include "../common/NativeHandles.h"
#include <string>

struct SshfsTarget {
    std::wstring       drive, remote, login, port;
    static SshfsTarget Parse(const std::wstring& text);
    bool               Matches(const std::wstring& device) const;
};

class SshfsWatch {
    NativeHandles::Handle cancel, worker;
    NativeHandles::Handle probes[2], repair;
    bool                  restorePending{};
    std::wstring          probeVolume, repairVolume;
    SshfsTarget           target;
    ULONGLONG             lastAttempt{}, previousAttempt{};
    static DWORD WINAPI   Run(void* context);
    void                  Monitor();

  public:
    ~SshfsWatch() { Stop(); }
    void       Configure(const std::wstring& text);
    void       Stop();
    bool       Active() const { return !!worker; }
    bool       Configured() const { return !target.drive.empty(); }
    static int Helper(const std::wstring& args, const std::wstring& config);
};
