#include "../src/common/Win32.h"

#include "../src/app/HangWatch.h"
#include "../src/common/DebugLog.h"
#include <cstdio>

using namespace TraySupport;

// The copy in a fresh test folder has its own path and never targets the installed application.
static int Fixture(const std::wstring& mode) {
    if (mode.ends_with(L".qdr"))
        return MoveFileW(mode.c_str(), (mode + L".restarted").c_str()) ? 0 : 1;
    WNDCLASSW wc{};
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpfnWndProc   = DefWindowProcW;
    wc.lpszClassName = L"ATL:HangWatchFixture";
    if (!RegisterClassW(&wc))
        return 2;
    auto window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"Q-Dir fixture", WS_POPUP | WS_VISIBLE, -30000, -30000, 20,
                                  20, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window)
        return 3;
    MSG message;
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
    if (mode == L"--hang") {
        Sleep(75000);
        return 4;
    }
    Sleep(10000);
    auto until = GetTickCount64() + 4000;
    while (GetTickCount64() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (!IsWindow(window))
            return 5;
        Sleep(10);
    }
    DestroyWindow(window);
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2)
        return Fixture(argv[1]);
    auto self = ExePath();
    auto root =
        self.substr(0, self.find_last_of(L'\\')) + L"\\watch " + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    auto target = root + L"\\Q-Dir_x64.exe";
    auto layout = root + L"\\test layout.qdr";
    if (!CreateDirectoryW(root.c_str(), nullptr) || !CopyFileW(self.c_str(), target.c_str(), TRUE))
        return 1;
    NativeHandles::Handle marker(CreateFileW(layout.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr));
    if (!marker)
        return 2;
    marker.Reset();
    DebugLog::Initialize(root);
    HangWatch watch;
    watch.Configure(L"[HangWatch]\nEnabled=1\nExecutable=C:\\Windows\\explorer.exe\n");
    if (watch.Active() || watch.Configured())
        return 3;
    auto config = L"[HangWatch]\nEnabled=1\nForceRestart=1\nExecutable=" + target + L"\nLayout=" + layout;
    watch.Configure(config);
    auto  brief = LaunchProcess(target, L"--brief", root, true);
    DWORD code{};
    if (!watch.Active() || !brief || WaitForSingleObject(brief, 17000) != WAIT_OBJECT_0 || !GetExitCodeProcess(brief, &code) || code)
        return 4;
    Sleep(2500);
    if (GetFileAttributesW(layout.c_str()) == INVALID_FILE_ATTRIBUTES)
        return 5;
    puts("PASS brief stall and manual exit");
    auto hung = LaunchProcess(target, L"--hang", root, true);
    if (!hung || WaitForSingleObject(hung, 54000) != WAIT_OBJECT_0 || !GetExitCodeProcess(hung, &code) || code != 1)
        return 6;
    for (int i = 0; i < 50 && GetFileAttributesW(layout.c_str()) != INVALID_FILE_ATTRIBUTES; ++i)
        Sleep(100);
    watch.Configure(L"");
    if (watch.Active() || GetFileAttributesW((layout + L".restarted").c_str()) == INVALID_FILE_ATTRIBUTES)
        return 7;
    puts("PASS hung window, verified process exit, restart with layout, disable");
    return 0;
}
