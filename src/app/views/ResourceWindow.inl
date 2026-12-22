#pragma once
#include "../../ui/UiStyle.h"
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
static LRESULT CALLBACK ResourceProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_TIMER) {
        SetWindowTextW(app.resources.text, ResourceReport().c_str());
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(h, ResourceTimer);
        app.resources = {};
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
static void ShowResources() {
    if (app.resources.window) {
        SetForegroundWindow(app.resources.window);
        return;
    }
    app.resources.window =
        CreateWindowExW(WS_EX_APPWINDOW, L"Crli.TrayGroups.Resources", L"TrayGroups · 资源占用", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                        CW_USEDEFAULT, CW_USEDEFAULT, 540, 420, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    UiStyle::FitClient(app.resources.window, 540, 350);
    app.resources.text = UiStyle::Child(app.resources.window, L"STATIC", ResourceReport().c_str(), SS_NOPREFIX | WS_TABSTOP,
                                        UiStyle::Scale(app.resources.window, 18), UiStyle::Scale(app.resources.window, 16),
                                        UiStyle::Scale(app.resources.window, 504), UiStyle::Scale(app.resources.window, 320), 0, app.font);
    SetTimer(app.resources.window, ResourceTimer, 1000, nullptr);
    ShowWindow(app.resources.window, SW_SHOW);
    SetForegroundWindow(app.resources.window);
}
