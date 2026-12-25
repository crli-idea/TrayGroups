#include "../common/Win32.h"

#include "../common/NativeResources.h"
#include "../ui/TraySettingsIds.h"
#include "Dialogs.h"

std::wstring ResourceWindow::Report() {
    auto  actual  = NativeResources::Read();
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    wchar_t report[2304]{};
    auto    wall   = GetTickCount64();
    double percent = lastTick && wall > lastTick
                         ? (actual.cpuSeconds - lastCpu) * 100000.0 / (wall - lastTick) / std::max(1ul, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS))
                         : 0;
    lastTick       = wall;
    lastCpu        = actual.cpuSeconds;
    swprintf_s(report,
               L"TrayGroups.exe · 原生 Win32\r\n\r\n任务管理器口径（专用工作集）：%.2f "
               L"MiB\r\n专用提交内存：%.2f MiB\r\n总工作集（含共享内存）：%.2f MiB\r\nCPU 当前：%.2f "
               L"%%    累计：%.2f 秒\r\n线程：%u（每 5 秒采样）    句柄：%lu\r\n分组数量：%u    "
               L"托盘项目：%llu\r\n已折叠原图标：%llu    转发失败：%u",
               actual.privateWorking / 1048576.0, actual.privateCommit / 1048576.0, actual.working / 1048576.0, percent, lastCpu,
               NativeResources::ThreadCount(), handles, (unsigned)session->rules.config.GroupNames().size(),
               (unsigned long long)session->icons.size(), (unsigned long long)session->recovery.records.size(), session->forwardingFailures);
    std::wstring result = report;
    if (showCapture) {
        wchar_t sample[100]{};
        swprintf_s(sample, L"\r\n\r\n最近截图采样峰值（专用工作集）：%.2f MiB\r\n不强制清空工作集。",
                   CaptureTimer::PeakPrivateWorkingSet() / 1048576.0);
        result += sample;
    }
    if (!session->lastError.empty())
        result += L"\r\n最近状态：" + session->lastError;
    return result;
}
static INT_PTR CALLBACK ResourceProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(h, DWLP_USER, l);
        SetTimer(h, 1, 1000, nullptr);
    } else if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(w) == IDCANCEL))
        return DestroyWindow(h);
    auto* state = (ResourceWindow*)GetWindowLongPtrW(h, DWLP_USER);
    if (!state)
        return FALSE;
    if (msg == WM_DESTROY)
        *state = {};
    if (msg != WM_INITDIALOG && msg != WM_TIMER)
        return FALSE;
    return SetDlgItemTextW(h, IDC_DETAIL_TEXT, state->Report().c_str());
}
void ResourceWindow::Show(const TraySession& tray, HICON icon, bool captureEnabled) {
    showCapture = captureEnabled;
    if (!window) {
        session = &tray;
        window  = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RESOURCES), nullptr, ResourceProc, (LPARAM)this);
        if (window)
            SendMessageW(window, WM_SETICON, ICON_SMALL, (LPARAM)icon);
    }
    if (window)
        SetForegroundWindow(window);
}
