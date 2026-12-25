#pragma once
#include <windows.h>

#include "../config/Node.h"
// 截图模块的公共接口：主程序只调用这些操作，调度和 PNG 编码留在 .cpp 中。
// 除后台截图工作线程外，这些函数均由主窗口消息线程调用；本头文件不创建线程。
namespace CaptureTimer {
// 使用宿主窗口接收计时和完成消息；配置、截图目录以 directory 为便携根目录。
void Initialize(HWND owner, const std::wstring& directory, const Config::Node& options);
// 宿主必须把这两种消息分别交回 OnCompletion / OnTimer，保持截图状态与 UI 同步。
inline constexpr UINT IntegratedTimer = WM_APP + 30, IntegratedDone = WM_APP + 31;
bool                  IsBusy();
// 属性页编辑使用值副本；校验不写盘，应用成功后重新计算下次截图时间。
struct Preferences {
    std::wstring directory, format = L"HH-mm";
    unsigned     intervalMinutes                      = 10;
    bool         operator==(const Preferences&) const = default;
};
Preferences GetPreferences();
SIZE_T      PeakPrivateWorkingSet();
bool        StagePreferences(const Preferences& value, Config::Node& options, std::wstring& error);
void        ApplyPreferences(const Preferences& value);
ULONGLONG   Now();
void        OnTimer(ULONGLONG now = Now());
void        Reschedule(ULONGLONG now = Now());
void        ReloadPreferences(const Config::Node& options);
// 锁屏跳过截图，解锁后按所选间隔重新对齐，不补拍错过的时间点。
void OnSessionChange(WPARAM event);
void OnCompletion(bool success);
// 先阻止新任务，再等待 IsBusy() 为 false，最后才可 Shutdown；不会强杀正在写图的线程。
void         PrepareStop();
std::wstring StatusText(bool compact = false);
bool         IsPaused();
std::wstring MenuStatus();
void         QueueCapture();
void         TogglePause();
void         OpenFolder();
void         Shutdown();
} // namespace CaptureTimer

struct CaptureApi {
    decltype(&CaptureTimer::GetPreferences)        preferences;
    decltype(&CaptureTimer::StagePreferences)      stage;
    decltype(&CaptureTimer::ApplyPreferences)      apply;
    decltype(&CaptureTimer::StatusText)            status;
    decltype(&CaptureTimer::PeakPrivateWorkingSet) peak;
};
