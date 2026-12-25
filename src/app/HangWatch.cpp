#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "../config/PortableIni.h"
#include "HangWatch.h"
#include <tlhelp32.h>
#include <wtsapi32.h>

using namespace TraySupport;
namespace {
constexpr DWORD     Interval = 500, ProbeTimeout = 250;
constexpr ULONGLONG Cooldown = 600000, Hour = 3600000;

bool LocalPath(const std::wstring& path) {
    return path.size() > 3 && path[1] == L':' && path[2] == L'\\' && path.find(L'"') == path.npos &&
           GetDriveTypeW(path.substr(0, 3).c_str()) == DRIVE_FIXED;
}

bool DesktopActive() {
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

// A Ghost window belongs to Windows. Only the real Q-Dir top-level window may
// qualify, and a second visible window of this executable vetoes recovery.
struct Scan {
    const std::wstring&  path;
    bool                 includeDialogs;
    HWND                 main{};
    static BOOL CALLBACK Visit(HWND window, LPARAM param) {
        if (!IsWindowVisible(window))
            return TRUE;
        auto&   scan = *reinterpret_cast<Scan*>(param);
        wchar_t type[128]{};
        GetClassNameW(window, type, std::size(type));
        const bool candidate = !wcsncmp(type, L"ATL:", 4);
        if ((!candidate && !scan.includeDialogs) || !wcscmp(type, L"Ghost"))
            return TRUE;
        auto pid = WindowPid(window);
        if (pid == GetCurrentProcessId())
            return TRUE;
        auto process = QueryProcess(pid);
        if (!process || _wcsicmp(ProcessPath(process).c_str(), scan.path.c_str()))
            return TRUE;
        if (scan.main || GetWindow(window, GW_OWNER) || !IsWindowEnabled(window) || !candidate || !WindowText(window).starts_with(L"Q-Dir "))
            return FALSE;
        scan.main = window;
        return TRUE;
    }
};

HWND SingleWindow(const std::wstring& exe, bool includeDialogs = true) {
    Scan scan{exe, includeDialogs};
    return EnumWindows(Scan::Visit, reinterpret_cast<LPARAM>(&scan)) ? scan.main : nullptr;
}

bool ProbeTimedOut(HWND window) {
    DWORD_PTR result{};
    auto      start = GetTickCount64();
    SetLastError(ERROR_SUCCESS);
    if (SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_BLOCK | SMTO_ERRORONEXIT, ProbeTimeout, &result))
        return false;
    DWORD error = GetLastError();
    return error == ERROR_TIMEOUT || (!error && GetTickCount64() - start >= ProbeTimeout);
}

// A new instance can be starting before its first visible window exists.
bool AnotherInstance(const std::wstring& exe, DWORD original) {
    NativeHandles::Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W       entry{sizeof(entry)};
    DWORD                 session;
    if (!snapshot || !ProcessIdToSessionId(GetCurrentProcessId(), &session) || !Process32FirstW(snapshot, &entry))
        return true;
    const auto name = FileName(exe);
    do {
        DWORD id = entry.th32ProcessID, other;
        if (id == original || !entry.cntThreads || _wcsicmp(name.c_str(), entry.szExeFile))
            continue;
        if (!ProcessIdToSessionId(id, &other))
            return true;
        if (other != session)
            continue;
        auto process = QueryProcess(id);
        if (!process || !_wcsicmp(ProcessPath(process).c_str(), exe.c_str()))
            return true;
    } while (Process32NextW(snapshot, &entry));
    return GetLastError() != ERROR_NO_MORE_FILES;
}
} // namespace

void HangWatch::Stop() {
    if (!worker)
        return;
    SetEvent(cancel);
    WaitForSingleObject(worker, INFINITE);
    worker.Reset();
    cancel.Reset();
    DebugLog::Write(L"QDIR watch stopped");
}

void HangWatch::Configure(const std::wstring& text) {
    Stop();
    exe.clear();
    auto fields = PortableIni::Section(text, L"[hangwatch]");
    if (fields[L"enabled"] != L"1")
        return;
    const auto& path = fields[L"executable"];
    auto        name = FileName(path);
    layout           = fields[L"layout"];
    if (!LocalPath(path) || (name != L"q-dir_x64.exe" && name != L"q-dir.exe") ||
        (!layout.empty() && (!LocalPath(layout) || !Lower(layout).ends_with(L".qdr")))) {
        DebugLog::Write(L"QDIR watch invalid executable or layout");
        return;
    }
    const auto& seconds = fields[L"hangseconds"];
    hangSeconds         = HangTimer::DefaultSeconds;
    if (!seconds.empty()) {
        auto value = wcstoul(seconds.c_str(), nullptr, 10);
        if (seconds.find_first_not_of(L"0123456789") != seconds.npos || value < 5 || value > 3600) {
            DebugLog::Write(L"QDIR watch invalid HangSeconds");
            return;
        }
        hangSeconds = value;
    }
    exe    = path;
    force  = fields[L"forcerestart"] == L"1";
    cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (cancel)
        worker = CreateThread(nullptr, 0, Run, this, 0, nullptr);
    DebugLog::Write(worker ? L"QDIR watch started force=" + std::to_wstring(force) + L" hangSeconds=" + std::to_wstring(hangSeconds)
                           : L"QDIR watch start failed");
}

DWORD WINAPI HangWatch::Run(void* context) {
    auto&                 watch = *static_cast<HangWatch*>(context);
    HWND                  tracked{};
    DWORD                 observed = 0;
    ULONGLONG             previous = 0;
    HangTimer             timer;
    NativeHandles::Handle process;
    while (WaitForSingleObject(watch.cancel, timer.Wait(GetTickCount64(), Interval, ProbeTimeout)) == WAIT_TIMEOUT) {
        auto now = GetTickCount64();
        if ((watch.lastAttempt && now - watch.lastAttempt < Cooldown) || (watch.previousAttempt && now - watch.previousAttempt < Hour))
            continue;
        auto       window = SingleWindow(watch.exe, false);
        const auto pid    = window ? WindowPid(window) : 0;
        if (pid && pid != observed)
            DebugLog::Write(L"QDIR monitoring pid=" + std::to_wstring(pid));
        observed            = pid;
        const auto started  = GetTickCount64();
        const bool timedOut = pid && ProbeTimedOut(window);
        const auto finished = GetTickCount64();
        if (!timedOut || SingleWindow(watch.exe) != window || !DesktopActive()) {
            if (tracked)
                DebugLog::Write(L"QDIR recovery cancelled: window recovered or no longer eligible");
            tracked = nullptr;
            timer.Observe(false, started, finished);
            process.Reset();
            continue;
        }
        if (tracked != window || GetProcessId(process) != pid || WaitForSingleObject(process, 0) != WAIT_TIMEOUT ||
            started - previous > Interval * 3) {
            process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            tracked = nullptr;
            if (!process || !ProcessStart(process) || _wcsicmp(ProcessPath(process).c_str(), watch.exe.c_str()))
                continue;
            timer   = {};
            tracked = window;
            DebugLog::Write(L"QDIR suspected hang pid=" + std::to_wstring(pid));
        }
        previous = started;
        if (!timer.Observe(true, started, finished, watch.hangSeconds) || !IsHungAppWindow(window))
            continue;
        bool ok = watch.Recover(tracked, process);
        timer   = {};
        DebugLog::Write(L"QDIR recovery pid=" + std::to_wstring(pid) + (ok ? L" relaunched" : L" skipped or failed"));
        process.Reset();
        tracked = nullptr;
    }
    return 0;
}

bool HangWatch::Recover(HWND window, HANDLE process) {
    const DWORD pid       = GetProcessId(process);
    auto        stillHung = [&] {
        return ProbeTimedOut(window) && IsHungAppWindow(window) && SingleWindow(exe) == window && WindowPid(window) == pid && DesktopActive() &&
               !AnotherInstance(exe, pid) && WaitForSingleObject(process, 0) == WAIT_TIMEOUT && WaitForSingleObject(cancel, 0) == WAIT_TIMEOUT;
    };
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES ||
        (!layout.empty() && GetFileAttributesW(layout.c_str()) == INVALID_FILE_ATTRIBUTES) || !stillHung())
        return false;
    DebugLog::Write(L"QDIR requesting close pid=" + std::to_wstring(pid));
    if (!PostMessageW(window, WM_CLOSE, 0, 0))
        return false;
    previousAttempt = lastAttempt;
    lastAttempt     = GetTickCount64();
    HANDLE events[]{cancel, process};
    auto   exit = WaitForMultipleObjects(2, events, FALSE, 5000);
    if (exit == WAIT_TIMEOUT && force) {
        NativeHandles::Handle target(OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (!target || ProcessStart(target) != ProcessStart(process) || _wcsicmp(ProcessPath(target).c_str(), exe.c_str()) || !stillHung() ||
            !TerminateProcess(target, 1))
            return false;
        DebugLog::Write(L"QDIR forced close pid=" + std::to_wstring(pid));
        exit = WaitForMultipleObjects(2, events, FALSE, 60000);
    }
    if (exit != WAIT_OBJECT_0 + 1 || !DesktopActive() || AnotherInstance(exe, pid) || WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT)
        return false;
    std::wstring args = layout.empty() ? L"" : L"\"" + layout + L"\"";
    return !!LaunchProcess(exe, args, exe.substr(0, exe.find_last_of(L'\\')));
}
