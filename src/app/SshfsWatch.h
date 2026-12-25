#pragma once
#include "../common/NativeHandles.h"
#include "../common/TraySupport.h"
#include "../config/Node.h"
#include <string>

struct SshfsTarget {
    std::wstring       drive, remote, login, port;
    static SshfsTarget Mapping(std::wstring drive, const std::wstring& remote);
    bool               Matches(const std::wstring& device) const;
};

// 空配置表示发现本机持久映射。只填一项时拒绝启用，不扩大监测范围。
struct SshfsSelection {
    bool                  automatic{};
    SshfsTarget           fixed;
    explicit              operator bool() const { return automatic || !fixed.drive.empty(); }
    static SshfsSelection Parse(const Config::Node& options);
    static std::wstring   Saved(const std::wstring& drive);
    SshfsTarget           Resolve(const std::wstring& drive, const std::wstring& remote) const;
};

class DriveWatch {
    NativeHandles::Handle cancel, worker;
    NativeHandles::Handle probes[2], repair;
    bool                  restorePending{};
    std::wstring          probeVolume, repairVolume;
    SshfsTarget           target;
    ULONGLONG             lastAttempt{}, previousAttempt{};
    static DWORD WINAPI   Run(void* context);
    void                  CancelProbes();
    void                  Monitor();

  public:
    ~DriveWatch() { Stop(); }
    void Start(const SshfsTarget& next);
    void Stop();
};

class SshfsWatch {
    SshfsSelection                     selection;
    std::map<std::wstring, DriveWatch> drives;
    HWND                               owner{};

  public:
    static constexpr UINT ScanTimer = WM_APP + 52;
    ~SshfsWatch() { Stop(); }
    void       Configure(HWND window, const Config::Node& options);
    void       Resume(HWND window);
    void       Scan();
    void       Stop();
    bool       Active() const { return owner != nullptr; }
    bool       Configured() const { return bool(selection); }
    static int Helper(const std::wstring& args, const Config::Node& config);
};
