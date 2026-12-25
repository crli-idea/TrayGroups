#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "../config/PortableIni.h"
#include "SshfsWatch.h"
#include <tlhelp32.h>
#include <winnetwk.h>
#include <wtsapi32.h>

using namespace TraySupport;
namespace {
constexpr DWORD     Interval = 3000, ProbeTimeout = 2500;
constexpr ULONGLONG Cooldown = 600000, Hour = 3600000;

std::wstring Device(const std::wstring& drive) {
    wchar_t buffer[2048]{};
    if (QueryDosDeviceW(drive.c_str(), buffer, std::size(buffer)))
        return buffer;
    return GetLastError() == ERROR_FILE_NOT_FOUND ? L"" : L"?";
}

bool ActiveDesktop() {
    HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop)
        return false;
    wchar_t name[128]{};
    DWORD   bytes     = 0;
    bool    available = GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), &bytes) && !_wcsicmp(name, L"Default");
    CloseDesktop(desktop);
    LPWSTR data = nullptr;
    if (!available || !WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx, &data, &bytes))
        return false;
    auto info   = reinterpret_cast<const WTSINFOEXW*>(data);
    bool active = bytes >= sizeof(*info) && info->Level == 1 && info->Data.WTSInfoExLevel1.SessionState == WTSActive &&
                  info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_UNLOCK;
    WTSFreeMemory(data);
    return active;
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
    WIN32_FIND_DATAW file{};
    HANDLE           search = FindFirstFileW((target.drive + L"\\*").c_str(), &file);
    if (search == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : error;
    }
    FindClose(search);
    return ERROR_SUCCESS;
}

bool Reachable(const SshfsTarget& target, HANDLE cancel) {
    wchar_t system[MAX_PATH]{};
    if (!GetSystemDirectoryW(system, MAX_PATH))
        return false;
    auto client = std::wstring(system) + L"\\OpenSSH\\sftp.exe";
    auto args   = L"-q -b NUL -o BatchMode=yes -o StrictHostKeyChecking=yes -o PreferredAuthentications=publickey -o ConnectTimeout=4 -P " +
                  target.port + L" " + target.login;
    auto sftp   = LaunchProcess(client, args, system, true);
    if (!sftp)
        return false;
    HANDLE events[]{cancel, sftp};
    if (WaitForMultipleObjects(2, events, FALSE, 7000) != WAIT_OBJECT_0 + 1) {
        TerminateProcess(sftp, ERROR_CANCELLED);
        return false;
    }
    DWORD code;
    return GetExitCodeProcess(sftp, &code) && code == 0;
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

int SshfsWatch::Helper(const std::wstring& args, const std::wstring& config) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    auto split = args.find(L' ');
    if (split == args.npos || args.size() < split + 4)
        return ERROR_INVALID_PARAMETER;
    // 子进程重新读取配置、盘符和卷。映射已变更时拒绝操作新目标。
    auto drive = args.substr(split + 1, 2);
    if (drive.front() < L'A' || drive.front() > L'Z' || drive[1] != L':')
        return ERROR_INVALID_PARAMETER;
    auto target   = SshfsSelection::Parse(ReadText(config)).Resolve(drive, SshfsSelection::Saved(drive));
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
        watch.Stop();
}
void SshfsWatch::Configure(HWND window, const std::wstring& text) {
    Stop();
    selection = SshfsSelection::Parse(text);
    if (!Configured())
        return;
    owner = window;
    Scan();
    if (!SetTimer(owner, ScanTimer, 15000, nullptr))
        DebugLog::Write(L"SSHFS scan timer failed");
}
void SshfsWatch::Scan() {
    if (!owner)
        return;
    for (std::wstring drive = L"A:"; drive.front() <= L'Z'; ++drive.front()) {
        if (!selection.automatic && drive != selection.fixed.drive) {
            drives.erase(drive);
            continue;
        }
        auto target = selection.Resolve(drive, SshfsSelection::Saved(drive));
        if (target.drive.empty())
            drives.erase(drive);
        else if (drives.contains(drive) || target.Matches(Device(drive)))
            drives[drive].Start(target);
    }
}

void DriveWatch::Stop() {
    if (!worker)
        return;
    SetEvent(cancel);
    WaitForSingleObject(worker, INFINITE);
    worker.Reset();
    cancel.Reset();
    DebugLog::Write(L"SSHFS watch stopped");
}

void DriveWatch::Start(const SshfsTarget& next) {
    if (worker && target.remote == next.remote)
        return;
    Stop();
    if (next.drive != target.drive || next.remote != target.remote) {
        repair.Reset();
        repairVolume.clear();
        probeVolume.clear();
        lastAttempt = previousAttempt = 0;
        restorePending                = false;
    }
    target = next;
    cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (cancel)
        worker = CreateThread(nullptr, 0, Run, this, 0, nullptr);
    DebugLog::Write(worker ? L"SSHFS watch started " + target.drive : L"SSHFS watch start failed");
}

DWORD WINAPI DriveWatch::Run(void* context) {
    static_cast<DriveWatch*>(context)->Monitor();
    return 0;
}

void DriveWatch::Monitor() {
    bool         healthy = false;
    std::wstring suspect;
    ULONGLONG    confirmAfter = 0;
    DWORD        delay        = 0;
    while (WaitForSingleObject(cancel, delay) == WAIT_TIMEOUT) {
        delay        = Interval;
        auto current = Device(target.drive);
        bool changed = !Saved(target) || (!current.empty() && !target.Matches(current));
        if (changed || !ActiveDesktop()) {
            suspect.clear();
            healthy = false;
            if (changed)
                restorePending = false;
            continue;
        }

        // A repair owns both disconnect and reconnect. Never terminate it between them.
        if (repair) {
            if (WaitForSingleObject(repair, 0) == WAIT_TIMEOUT)
                continue;
            DWORD code = ERROR_GEN_FAILURE;
            GetExitCodeProcess(repair, &code);
            repair.Reset();
            LogResult(L"repair returned", code);
            if (code == ERROR_BUSY && current == repairVolume) {
                restorePending = false;
                delay          = 30000;
                continue;
            }
            if (code == ERROR_DEVICE_IN_USE)
                DebugLog::Write(L"SSHFS old volume still present; check WinFsp");
        }
        if (current.empty()) {
            suspect.clear();
            healthy = false;
            if (restorePending && Reachable(target, cancel) && ActiveDesktop() && WaitForSingleObject(cancel, 0) == WAIT_TIMEOUT) {
                repair = Child(L"attach", target.drive + repairVolume);
                delay  = 30000;
            }
            continue;
        }
        if (restorePending && current != repairVolume)
            restorePending = false;

        // Keep timed-out reads alive to detect recovery. Never stack more than
        // two requests on a blocked WinFsp volume, even during an outage.
        if (probeVolume != current) {
            for (auto& stale : probes) {
                if (stale)
                    TerminateProcess(stale, ERROR_CANCELLED);
                stale.Reset();
            }
            probeVolume = current;
            healthy     = false;
            suspect.clear();
        }
        auto recovered = [&] {
            bool success = false;
            for (auto& stale : probes) {
                if (!stale || WaitForSingleObject(stale, 0) != WAIT_OBJECT_0)
                    continue;
                DWORD status;
                if (GetExitCodeProcess(stale, &status) && status == NO_ERROR)
                    success = true;
                stale.Reset();
            }
            return success;
        };
        if (recovered())
            suspect.clear();
        auto&      probe   = probes[0] ? probes[1] : probes[0];
        DWORD      code    = ERROR_TIMEOUT;
        const auto started = GetTickCount64();
        if (!probe) {
            probe = Child(L"probe", target.drive + current);
            if (!probe) {
                suspect.clear();
                continue;
            }
            HANDLE events[]{cancel, probe};
            auto   wait = WaitForMultipleObjects(2, events, FALSE, ProbeTimeout);
            if (wait == WAIT_OBJECT_0)
                break;
            if (wait == WAIT_OBJECT_0 + 1) {
                if (!GetExitCodeProcess(probe, &code))
                    code = ERROR_GEN_FAILURE;
                probe.Reset();
            } else if (wait != WAIT_TIMEOUT) {
                suspect.clear();
                continue;
            }
        }
        if (code == NO_ERROR || recovered()) {
            if (!healthy)
                DebugLog::Write(L"SSHFS directory readable " + target.drive);
            healthy        = true;
            restorePending = false;
            suspect.clear();
            continue;
        }
        healthy = false;
        if (code == ERROR_ACCESS_DENIED || code == ERROR_INVALID_PARAMETER || code == ERROR_NOT_CONNECTED || Device(target.drive) != current) {
            suspect.clear();
            continue;
        }
        if (suspect != current) {
            LogResult(L"probe failed", code);
            suspect      = current;
            confirmAfter = started + 2 * ProbeTimeout;
            delay        = 0;
            continue;
        }
        auto now = GetTickCount64();
        // Fast errors must not turn the immediate retry into an instant disconnect.
        if (now < confirmAfter) {
            delay = static_cast<DWORD>(confirmAfter - now);
            continue;
        }
        if ((lastAttempt && now - lastAttempt < Cooldown) || (previousAttempt && now - previousAttempt < Hour))
            continue;
        if (!Reachable(target, cancel) || Device(target.drive) != current || !ActiveDesktop()) {
            DebugLog::Write(L"SSHFS recovery deferred; check direct SFTP or mount");
            delay = 30000;
            continue;
        }
        if (recovered() || WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT || Device(target.drive) != current) {
            suspect.clear();
            continue;
        }
        repair = Child(L"remount", target.drive + current);
        if (repair) {
            previousAttempt = lastAttempt;
            lastAttempt     = GetTickCount64();
            restorePending  = true;
            repairVolume    = current;
            DebugLog::Write(L"SSHFS requesting guarded remount " + target.drive);
            // A completed repair wakes the worker immediately to verify the new volume.
            HANDLE events[]{cancel, repair};
            if (WaitForMultipleObjects(2, events, FALSE, 20000) == WAIT_OBJECT_0 + 1)
                delay = 0;
        }
        suspect.clear();
    }
    for (auto& probe : probes) {
        if (probe && WaitForSingleObject(probe, 0) == WAIT_TIMEOUT)
            TerminateProcess(probe, ERROR_CANCELLED);
        probe.Reset();
    }
}
