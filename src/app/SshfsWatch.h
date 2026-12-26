#pragma once
#include "../common/tg/win32/NativeHandles.h"
#include "../common/TraySupport.h"
#include "../config/Node.h"
#include <string>

struct SshfsTarget {
    std::wstring       drive, remote, login, port;
    bool               operator==(const SshfsTarget&) const = default;
    static SshfsTarget Mapping(std::wstring drive, const std::wstring& remote);
    bool               Matches(const std::wstring& device) const;
};

// 空配置表示发现本机持久映射。只填一项时拒绝启用，不扩大监测范围。
struct SshfsSelection {
    bool                  automatic{};
    SshfsTarget           fixed;
    bool                  operator==(const SshfsSelection&) const = default;
    explicit              operator bool() const { return automatic || !fixed.drive.empty(); }
    static SshfsSelection Parse(const Config::Node& options);
    static std::wstring   Saved(const std::wstring& drive);
    SshfsTarget           Resolve(const std::wstring& drive, const std::wstring& remote) const;
};

// 同一卷最多有两次未完成读取，至少两次失败且连续五秒才允许进一步核对。
struct ProbeWindow {
    ULONGLONG confirmAt{}, retryAt{}, nextRepair{}, hourlyLimit{};
    enum Step { Probe, Wait, Cooldown, Verify };
    Step Next(ULONGLONG started, ULONGLONG now, bool pending) {
        if (!started)
            return Probe;
        if (pending && now - started < 2500)
            return Wait;
        if (!confirmAt) {
            confirmAt = started + 5000;
            return Probe;
        }
        if (now < confirmAt)
            return Wait;
        return now < nextRepair ? Cooldown : Verify;
    }
    void Repaired(ULONGLONG now) {
        nextRepair  = std::max(now + 600000, hourlyLimit);
        hourlyLimit = now + 3600000;
    }
};
struct DriveWatch {
    SshfsTarget           target;
    std::wstring          volume;
    NativeHandles::Handle probes[2], sftp, repair;
    ProbeWindow           timing;
    ULONGLONG             started{};
    bool                  healthy{}, restorePending{};
    ~DriveWatch() { Reset(); }
    void Reset();
    void Tick(ULONGLONG now, const std::wstring& current, bool active);
};

class SshfsWatch {
    SshfsSelection                     selection;
    std::map<std::wstring, DriveWatch> drives;
    HWND                               owner{};

    ULONGLONG discoverAt{};

  public:
    static constexpr UINT ScanTimer = WM_APP + 52;
    ~SshfsWatch() { Stop(); }
    void       Configure(HWND window, const Config::Node& options);
    void       Resume(HWND window);
    void       Scan();
    void       Stop();
    bool       Matches(const Config::Node& options) const { return selection == SshfsSelection::Parse(options); }
    bool       Active() const { return owner != nullptr; }
    bool       Configured() const { return bool(selection); }
    static int Helper(const std::wstring& args, const Config::Node& config);
};
