#include "../../common/Win32.h"

#include "../../common/NativeResources.h"
#include "../FeatureApi.h"

namespace {
HWND         window{};
FeatureHost* host{};
double       lastCpu{};
ULONGLONG    lastTick{};

std::wstring Report() {
    auto  stats   = host->Stats();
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
               NativeResources::ThreadCount(), handles, (unsigned)stats.groups, (unsigned long long)stats.icons, (unsigned long long)stats.folded,
               stats.failures);
    std::wstring result = report;
    if (stats.peak) {
        wchar_t sample[100]{};
        swprintf_s(sample, L"\r\n\r\n最近截图采样峰值（专用工作集）：%.2f MiB\r\n不强制清空工作集。", *stats.peak / 1048576.0);
        result += sample;
    }
    if (!stats.lastError.empty())
        result += L"\r\n最近状态：" + stats.lastError;
    return result;
}
static INT_PTR CALLBACK ResourceProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG)
        SetTimer(h, 1, 1000, nullptr);
    else if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(w) == IDCANCEL))
        return DestroyWindow(h);
    else if (msg == WM_DESTROY) {
        window   = nullptr;
        lastTick = 0;
        host     = nullptr;
    }
    if (!host || (msg != WM_INITDIALOG && msg != WM_TIMER))
        return FALSE;
    return SetDlgItemTextW(h, IDC_DETAIL_TEXT, Report().c_str());
}
void Show(FeatureHost& app) {
    if (!window) {
        host   = &app;
        window = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RESOURCES), nullptr, ResourceProc, 0);
        if (window)
            SendMessageW(window, WM_SETICON, ICON_SMALL, GetClassLongPtrW(app.Window(), GCLP_HICON));
    }
    if (window)
        SetForegroundWindow(window);
}

constexpr MenuAction commands[]{
    {IDC_RESOURCES, L"资源占用", Show},
};
} // namespace
extern const Plugin ResourcesPlugin{
    .id      = PluginId::Resources,
    .actions = commands,
    .stop =
        [] {
            if (window)
                DestroyWindow(window);
        },
};
