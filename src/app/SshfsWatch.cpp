#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "../common/DesktopState.h"

#include "SshfsWatch.h"
#include <tlhelp32.h>
#include <winnetwk.h>

using namespace TraySupport;
namespace {
using NativeHandles::Handle;
constexpr DWORD Interval = 3000;

std::wstring Device(const std::wstring& drive) {
    wchar_t buffer[2048]{};
    if (QueryDosDeviceW(drive.c_str(), buffer, std::size(buffer)))
        return buffer;
    return GetLastError() == ERROR_FILE_NOT_FOUND ? L"" : L"?";
}

bool ActiveDesktop() {
    return DesktopState::DefaultInput() && DesktopState::Current().active;
}

// WinFsp can accept a disconnect even when clients have open files. Check
// transfer counters independently, including when several drives are mounted.
struct Traffic {
    DWORD    pid;
    uint64_t started, read, written, cycles;
    bool     operator==(const Traffic&) const = default;
};
std::vector<Traffic> Transfers() {
    NativeHandles::Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W       entry{sizeof(entry)};
    std::vector<Traffic>  result;
    if (!snapshot || !Process32FirstW(snapshot, &entry))
        return {};
    do {
        bool transport = !_wcsicmp(entry.szExeFile, L"ssh.exe");
        if (!transport && _wcsicmp(entry.szExeFile, L"sshfs.exe"))
            continue;
        DWORD session;
        if (!ProcessIdToSessionId(entry.th32ProcessID, &session))
            return {};
        if (session != 0)
            continue;
        auto        process = QueryProcess(entry.th32ProcessID);
        IO_COUNTERS counters{};
        auto        started = process ? ProcessStart(process) : 0;
        // SSHFS-Win uses Cygwin pipes. Windows may report zero transferred
        // bytes even while the SSH transport is moving data.
        ULONG64 cycles = 0;
        if (!started || !GetProcessIoCounters(process, &counters) || (transport && !QueryProcessCycleTime(process, &cycles)))
            return {};
        result.push_back({entry.th32ProcessID, started, counters.ReadTransferCount, counters.WriteTransferCount, cycles});
    } while (Process32NextW(snapshot, &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES)
        return {};
    return result;
}

bool Saved(const SshfsTarget& target) {
    return SshfsSelection::Saved(target.drive) == target.remote;
}

DWORD ReadDirectory(const SshfsTarget& target) {
    WIN32_FIND_DATAW                         file{};
    NativeHandles::Unique<HANDLE, FindClose> search(FindFirstFileW((target.drive + L"\\*").c_str(), &file));
    return search || GetLastError() == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : GetLastError();
}
// 只轮询本插件创建的进程。网络和目录访问绝不在窗口线程等待。
bool Running(HANDLE process) {
    return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
}
DWORD Collect(Handle& process) {
    DWORD code;
    bool  ok = GetExitCodeProcess(process, &code);
    process.Reset();
    return ok ? code : ERROR_GEN_FAILURE;
}
Handle Connect(const SshfsTarget& target) {
    wchar_t system[MAX_PATH]{};
    if (!GetSystemDirectoryW(system, MAX_PATH))
        return Handle{};
    auto client = std::wstring(system) + L"\\OpenSSH\\sftp.exe";
    auto args   = L"-q -b NUL -o BatchMode=yes -o StrictHostKeyChecking=yes -o PreferredAuthentications=publickey -o ConnectTimeout=4 -P " +
                  target.port + L" " + target.login;
    return LaunchProcess(client, args, system, true);
}

DWORD Attach(SshfsTarget& target) {
    if (!Device(target.drive).empty() || !Saved(target))
        return ERROR_ALREADY_ASSIGNED;
    NETRESOURCEW nr{};
    nr.dwType       = RESOURCETYPE_DISK;
    nr.lpLocalName  = target.drive.data();
    nr.lpRemoteName = target.remote.data();
    return WNetAddConnection2W(&nr, nullptr, nullptr, 0);
}

bool WaitForIdle() {
    auto before = Transfers();
    if (before.empty())
        return false;
    // A keepalive may fall in the first interval. Require a full quiet sample.
    for (int i = 0; i < 3; ++i) {
        Sleep(2000);
        auto after = Transfers();
        if (after == before)
            return true;
        if (after.empty())
            return false;
        before = std::move(after);
    }
    return false;
}

DWORD Remount(SshfsTarget& target, const std::wstring& original) {
    wchar_t remote[512]{};
    DWORD   length = std::size(remote);
    if (WNetGetConnectionW(target.drive.c_str(), remote, &length) != NO_ERROR || remote != target.remote)
        return ERROR_NOT_CONNECTED;
    if (!WaitForIdle() || !ActiveDesktop() || !Saved(target) || Device(target.drive) != original)
        return ERROR_BUSY;
    const DWORD code = WNetCancelConnection2W(target.drive.c_str(), 0, FALSE);
    if (code != NO_ERROR)
        return code;
    // Preserve the saved mapping. Explorer may restore it before we do.
    for (int i = 0; i < 60; ++i) {
        Sleep(200);
        auto current = Device(target.drive);
        if (current.empty())
            return Attach(target);
        if (current != original)
            return target.Matches(current) ? NO_ERROR : ERROR_ALREADY_ASSIGNED;
    }
    return ERROR_DEVICE_IN_USE;
}

NativeHandles::Handle Child(const std::wstring& action, const std::wstring& volume) {
    const auto path = ExePath();
    return LaunchProcess(path, L"--sshfs-" + action + L" " + volume, path.substr(0, path.find_last_of(L'\\')), true);
}

void LogResult(const std::wstring& event, DWORD code) {
    DebugLog::Write(L"SSHFS " + event + L" win32=" + std::to_wstring(code));
}
} // namespace

bool SshfsTarget::Matches(const std::wstring& device) const {
    if (drive.empty() || !device.starts_with(L"\\Device\\Volume{"))
        return false;
    const auto end = device.find(L'}');
    return end != device.npos && device.substr(end + 1) == remote.substr(1);
}

int SshfsWatch::Helper(const std::wstring& args, const Config::Node& config) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    auto split = args.find(L' ');
    if (split == args.npos || args.size() < split + 4)
        return ERROR_INVALID_PARAMETER;
    // 子进程重新读取配置、盘符和卷。映射已变更时拒绝操作新目标。
    auto drive = args.substr(split + 1, 2);
    if (drive.front() < L'A' || drive.front() > L'Z' || drive[1] != L':')
        return ERROR_INVALID_PARAMETER;
    auto target   = SshfsSelection::Parse(config).Resolve(drive, SshfsSelection::Saved(drive));
    auto original = args.substr(split + 3);
    if (!target.Matches(original))
        return ERROR_INVALID_PARAMETER;
    auto       action = args.substr(0, split);
    const auto volume = Device(target.drive);
    if (action == L"--sshfs-attach" && volume.empty() && ActiveDesktop())
        return Attach(target);
    if (volume != original)
        return ERROR_NOT_CONNECTED;
    if (action == L"--sshfs-probe")
        return ReadDirectory(target);
    if (action == L"--sshfs-remount")
        return Remount(target, volume);
    return ERROR_INVALID_PARAMETER;
}

void SshfsWatch::Stop() {
    if (owner)
        KillTimer(owner, ScanTimer);
    owner = nullptr;
    for (auto& [drive, watch] : drives)
        watch.Reset();
}
void SshfsWatch::Configure(HWND window, const Config::Node& options) {
    Stop();
    selection = SshfsSelection::Parse(options);
    Resume(window);
}
void SshfsWatch::Resume(HWND window) {
    if (!Configured() || owner)
        return;
    discoverAt = 0;
    if (!SetTimer(window, ScanTimer, 250, nullptr))
        return DebugLog::Write(L"SSHFS scan timer failed");
    owner = window;
    Scan();
}
void SshfsWatch::Scan() {
    if (!owner)
        return;
    auto now = GetTickCount64();
    if (now >= discoverAt) {
        discoverAt = now + 15000;
        for (std::wstring drive = L"A:"; drive.front() <= L'Z'; ++drive.front()) {
            auto target  = selection.Resolve(drive, SshfsSelection::Saved(drive));
            auto current = drives.find(drive);
            if (current != drives.end() && current->second.target.remote != target.remote)
                drives.erase(current);
            if (!target.drive.empty() && !drives.contains(drive) && target.Matches(Device(drive))) {
                drives[drive].target = std::move(target);
                DebugLog::Write(L"SSHFS watch started " + drive);
            }
        }
    }
    for (auto& [drive, watch] : drives)
        if (now >= watch.timing.retryAt)
            watch.Tick(now, Saved(watch.target) ? Device(drive) : L"?", ActiveDesktop());
}
void DriveWatch::Reset() {
    // 不打断已经开始的卸载/重挂。暂停也保留卷标识和修复频率限制。
    for (auto p : {&probes[0], &probes[1], &sftp}) {
        if (Running(*p))
            TerminateProcess(*p, ERROR_CANCELLED);
        p->Reset();
    }
    timing.retryAt = timing.confirmAt = started = 0;
}
void DriveWatch::Tick(ULONGLONG now, const std::wstring& current, bool active) {
    auto finish = [&](DWORD delay, bool readable = false) {
        Reset();
        timing.retryAt = now + delay;
        if (readable && !healthy)
            DebugLog::Write(L"SSHFS directory readable " + target.drive);
        healthy = readable;
        if (readable)
            restorePending = false;
    };
    if (!current.empty() && !target.Matches(current)) {
        restorePending = false;
        return finish(Interval);
    }
    if (!active)
        return finish(Interval);
    if (repair) {
        if (Running(repair))
            return;
        auto code = Collect(repair);
        LogResult(L"repair returned", code);
        if (code == ERROR_BUSY && current == volume) {
            restorePending = false;
            return finish(30000);
        }
        if (code == ERROR_DEVICE_IN_USE)
            DebugLog::Write(L"SSHFS old volume still present; check WinFsp");
    }
    if (!current.empty() && current != volume) {
        Reset();
        volume  = current;
        healthy = restorePending = false;
    }
    if (current.empty() && !restorePending)
        return finish(Interval);

    // 超时的读取仍可晚到成功。在发起修复之前持续检查，包括 SFTP 握手期间。
    for (auto& probe : probes) {
        if (!probe || Running(probe))
            continue;
        auto code = Collect(probe);
        if (!code)
            return finish(Interval, true);
        if (code == ERROR_ACCESS_DENIED || code == ERROR_INVALID_PARAMETER || code == ERROR_NOT_CONNECTED)
            return finish(Interval);
    }
    if (!sftp) {
        if (!current.empty()) {
            auto& slot = probes[0] ? probes[1] : probes[0];
            switch (timing.Next(started, now, probes[0] || probes[1])) {
            case ProbeWindow::Wait:
                return;
            case ProbeWindow::Cooldown:
                return finish(Interval);
            case ProbeWindow::Probe:
                if (started) {
                    healthy = false;
                    DebugLog::Write(L"SSHFS probe failed " + target.drive);
                }
                slot    = Child(L"probe", target.drive + volume);
                started = now;
                if (!slot)
                    finish(Interval);
                return;
            case ProbeWindow::Verify:
                break;
            }
        }
        sftp    = Connect(target);
        started = now;
        if (!sftp)
            return finish(30000);
        return;
    }
    if (Running(sftp) && now - started < 7000)
        return;
    if (Running(sftp) || Collect(sftp) != NO_ERROR) {
        DebugLog::Write(L"SSHFS recovery deferred; check direct SFTP or mount");
        return finish(30000);
    }
    repair = Child(current.empty() ? L"attach" : L"remount", target.drive + volume);
    if (repair && !current.empty()) {
        timing.Repaired(now);
        restorePending = true;
        DebugLog::Write(L"SSHFS requesting guarded remount " + target.drive);
    }
    finish(current.empty() ? 30000 : Interval);
}
