#pragma once
#include <windows.h>

#include "../common/tg/Form.h"
#include "../config/Node.h"
// 截图模块的公共接口：主程序只调用这些操作，调度和 PNG 编码留在 .cpp 中。
// 除后台截图工作线程外，这些函数均由主窗口消息线程调用；本头文件不创建线程。
struct CaptureApi;
namespace CaptureTimer {
extern const CaptureApi api;
// 使用宿主窗口接收计时和完成消息；配置、截图目录以 directory 为便携根目录。
void Initialize(HWND owner, const std::wstring& directory, const Config::Node& options);
void Reload(const Config::Node& options);
// 宿主必须把这两种消息分别交回 OnCompletion / OnTimer，保持截图状态与 UI 同步。
inline constexpr UINT IntegratedTimer = WM_APP + 30, IntegratedDone = WM_APP + 31;
bool                  IsBusy();
// 属性页编辑使用值副本；校验不写盘，应用成功后重新计算下次截图时间。
struct Preferences {
    std::wstring directory = L"Captures", format = L"HH-mm";
    unsigned     intervalMinutes                      = 10;
    bool         operator==(const Preferences&) const = default;
};
inline constexpr const wchar_t*             Formats[] = {L"HH-mm", L"HH-mm-ss", L"yyyy-MM-dd_HH-mm-ss", L"HH-mm-ss-fff"};
inline constexpr tg::ui::Field<Preferences> Fields[]  = {
    {L"interval_minutes", L"截图间隔", &Preferences::intervalMinutes, {1, 1440}, L"分钟，从每天零点起算", 0, {tg::ui::Control::Auto, L"定时"}},
    {L"output_directory", L"保存目录", &Preferences::directory, {}, L"", 32767, {tg::ui::Control::Folder, L"保存图片"}},
    {L"file_name_format", L"文件名格式", &Preferences::format, {}, L"可自定义", 255, {tg::ui::Control::Presets, L"保存图片", Formats}},
};
ULONGLONG Now();
void      OnTimer(ULONGLONG now = Now());
void      Reschedule(ULONGLONG now = Now());
// 锁屏跳过截图，解锁后按所选间隔重新对齐，不补拍错过的时间点。
void OnSessionChange(WPARAM event);
void OnCompletion(bool success);
// 先阻止新任务，再等待 IsBusy() 为 false，最后才可 Shutdown；不会强杀正在写图的线程。
void         PrepareStop();
bool         IsPaused();
std::wstring NextStatus(bool menu);
void         QueueCapture();
void         TogglePause();
void         OpenFolder();
void         Shutdown();
} // namespace CaptureTimer

struct CaptureApi {
    using Preferences = CaptureTimer::Preferences;
    Preferences (*preferences)();
    bool (*stage)(const Preferences&, Config::Node&, std::wstring&);
    void (*apply)(const Preferences&);
    std::wstring (*status)(bool);
    SIZE_T (*peak)();
};
