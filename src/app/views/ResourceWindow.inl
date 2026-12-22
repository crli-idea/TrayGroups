#pragma once
static std::wstring ResourceReport() {
    auto  actual  = NativeResources::Read();
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    unsigned    threads      = NativeResources::ThreadCount();
    wchar_t     report[2304] = {};
    double      cpu          = actual.cpuSeconds;
    auto&       previousCpu  = app.resources.lastCpu;
    auto&       previousWall = app.resources.lastTick;
    auto        wall         = GetTickCount64();
    SYSTEM_INFO sys;
    GetSystemInfo(&sys);
    double percent =
        previousWall && wall > previousWall ? (cpu - previousCpu) * 100000.0 / (wall - previousWall) / std::max(1ul, sys.dwNumberOfProcessors) : 0;
    previousCpu  = cpu;
    previousWall = wall;
    swprintf_s(report,
               L"TrayGroups.exe · 原生 Win32\r\n\r\n任务管理器口径（专用工作集）：%.2f "
               L"MiB\r\n专用提交内存：%.2f MiB\r\n总工作集（含共享内存）：%.2f MiB\r\nCPU 当前：%.2f "
               L"%%    累计：%.2f 秒\r\n线程：%u（每 5 秒采样）    句柄：%lu\r\n分组数量：%u    "
               L"托盘项目：%llu\r\n已折叠原图标：%llu    转发失败：%u\r\n\r\n"
               L"最近截图采样峰值（专用工作集）：%.2f MiB\r\n不强制清空工作集。",
               actual.privateWorking / 1048576.0, actual.privateCommit / 1048576.0, actual.working / 1048576.0, percent, cpu, threads, handles,
               (unsigned)app.rules.config.GroupNames().size(), (unsigned long long)app.icons.size(), (unsigned long long)app.recovery.records.size(),
               app.forwardingFailures, CaptureTimer::PeakPrivateWorkingSet() / 1048576.0);
    std::wstring result = report;
    if (!app.lastError.empty())
        result += L"\r\n最近状态：" + app.lastError;
    return result;
}
static INT_PTR CALLBACK ResourceProc(HWND h, UINT msg, WPARAM w, LPARAM) {
    if (msg == WM_INITDIALOG) {
        SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)(HICON)app.icon);
        SetTimer(h, ResourceTimer, 1000, nullptr);
    } else if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        return DestroyWindow(h);
    } else if (msg == WM_DESTROY) {
        app.resources = {};
        return TRUE;
    } else if (msg != WM_TIMER || w != ResourceTimer)
        return FALSE;
    return SetDlgItemTextW(h, IDC_DETAIL_TEXT, ResourceReport().c_str());
}
static void ShowResources() {
    auto& window = app.resources.window;
    if (!window)
        window = CreateDialogW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RESOURCES), nullptr, ResourceProc);
    if (window)
        SetForegroundWindow(window);
}
