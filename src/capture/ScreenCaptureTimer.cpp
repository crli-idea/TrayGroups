// 截图实现：按当天零点对齐间隔、按天保存、多屏条带读取和 PNG 编码。
// 宿主通过 CaptureTimer.h 调用；只在实际截图时创建临时工作线程。
#include "../common/Win32.h"

#include "../common/AppPaths.h"
#include "../common/DebugLog.h"
#include "../common/DesktopState.h"
#include "../common/tg/win32/NativeHandles.h"
#include "../common/NativeResources.h"
#include "../common/TraySupport.h"
#include "CaptureTimer.h"
#include <atomic>
#include <png.h>
#include <shlobj.h>
#include <string_view>

namespace CaptureTimer {
static Preferences           settings, pending;
static std::wstring          root;
static HWND                  mainWindow = nullptr;
static std::atomic<bool>     busy(false);
static NativeHandles::Handle worker;
static void                  JoinWorker() {
    // The completion message can arrive before the worker returns from DLL code.
    if (worker) {
        WaitForSingleObject(worker, INFINITE);
        worker.Reset();
    }
}
static std::atomic<SIZE_T> capturePeak(0);
static bool                paused = false, locked = false, stopRequested = false;
static ULONGLONG           nextTime         = 0;
static std::wstring        completionStatus = L"尚未截图";
using TraySupport::Json;
using TraySupport::WriteAll;
static void Log(const std::wstring& message) {
    DebugLog::Write(L"CAPTURE " + message);
}
static bool MakeDirectories(const std::wstring& p) {
    if (p.empty())
        return false;
    auto attributes = GetFileAttributesW(p.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES && SHCreateDirectoryExW(nullptr, p.c_str(), nullptr) == ERROR_SUCCESS)
        return true;
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}
static ULONGLONG Ticks(const SYSTEMTIME& t) {
    FILETIME f;
    if (!SystemTimeToFileTime(&t, &f))
        return 0;
    return TraySupport::FileTicks(f);
}
static SYSTEMTIME FromTicks(ULONGLONG n) {
    FILETIME   f{(DWORD)n, (DWORD)(n >> 32)};
    SYSTEMTIME t{};
    FileTimeToSystemTime(&f, &t);
    return t;
}
ULONGLONG Now() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return Ticks(t);
}
static bool ValidInterval(unsigned minutes) {
    return minutes >= 1 && minutes <= 1440;
}
static ULONGLONG Next(ULONGLONG ticks) {
    // Ticks 使用本地墙上时间，每天从零点重新对齐，最后一个间隔截止次日零点。
    constexpr ULONGLONG minute = 600000000, day = 1440 * minute;
    const auto          step    = (ValidInterval(settings.intervalMinutes) ? settings.intervalMinutes : 10) * minute;
    auto                elapsed = ticks % day;
    return ticks - elapsed + std::min(day, (elapsed / step + 1) * step);
}
static std::wstring FormatName(const std::wstring& format, const SYSTEMTIME& t) {
    std::wstring_view           f = format.empty() ? std::wstring_view(L"HH-mm") : format;
    std::wstring                r;
    constexpr std::wstring_view tokens   = L"yMdHhmsf";
    const int                   values[] = {t.wYear, t.wMonth, t.wDay, t.wHour, (t.wHour + 11) % 12 + 1, t.wMinute, t.wSecond, t.wMilliseconds};
    for (size_t i = 0; i < f.size();) {
        wchar_t c   = f[i];
        size_t  end = i + 1;
        while (end < f.size() && f[end] == c)
            end++;
        int n = (int)(end - i);
        if (auto token = tokens.find(c); token != tokens.npos) {
            int width = std::min(c == L'f' ? 3 : 6, n), value = values[token];
            if (c == L'y' && n == 2)
                value %= 100;
            if (c == L'f')
                value /= width == 1 ? 100 : width == 2 ? 10 : 1;
            wchar_t b[32];
            swprintf_s(b, L"%0*d", width, value);
            r += b;
        } else if (c == L'\'' || c == L'"') {
            size_t close = f.find(c, i + 1);
            if (close == std::wstring::npos)
                return L"";
            r += f.substr(i + 1, close - i - 1);
            end = close + 1;
        } else
            r += f.substr(i, end - i);
        i = end;
    }
    if (r.empty() || r.size() > 150 || r.back() == L'.' || r.back() == L' ')
        return L"";
    if (r.find_first_of(L"<>:\"/\\|?*") != r.npos || std::ranges::any_of(r, [](wchar_t ch) { return ch < 32; }))
        return {};
    std::wstring stem = r.substr(0, r.find(L'.'));
    if (!stem.empty())
        CharUpperBuffW(&stem[0], stem.size());
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        ((stem.size() == 4) && (stem.substr(0, 3) == L"COM" || stem.substr(0, 3) == L"LPT") && stem[3] >= L'1' && stem[3] <= L'9'))
        return L"";
    return r;
}
static Preferences ReadPreferences(const Config::Node& options) {
    Preferences next;
    auto        directory = options.Get(L"output_directory");
    if (directory.empty())
        directory = L"Captures";
    next.directory = directory.starts_with(L"\\\\") || (directory.size() > 1 && directory[1] == L':') ? directory : root + L"\\" + directory;
    if (auto format = options.Get(L"file_name_format"); !format.empty())
        next.format = std::move(format);
    auto interval = options.Get(L"interval_minutes");
    if (!interval.empty() && interval.find_first_not_of(L"0123456789") == std::wstring::npos) {
        auto minutes = wcstoul(interval.c_str(), nullptr, 10);
        if (ValidInterval(minutes))
            next.intervalMinutes = minutes;
    }
    return next;
}
static bool DesktopAvailable() {
    return !DesktopState::Current().locked && DesktopState::DefaultInput();
}
struct Monitor {
    RECT         rect;
    bool         primary;
    std::wstring name;
};
static BOOL CALLBACK MonitorProc(HMONITOR h, HDC, LPRECT, LPARAM p) {
    MONITORINFOEXW info{sizeof(info)};
    if (GetMonitorInfoW(h, &info))
        ((std::vector<Monitor>*)p)->push_back({info.rcMonitor, (info.dwFlags & MONITORINFOF_PRIMARY) != 0, info.szDevice});
    return TRUE;
}
static void SampleCapture() {
    capturePeak = std::max(capturePeak.load(), NativeResources::Read().privateWorking);
}

// 错误返回点只覆盖 libpng 和逐行写入，GDI 资源由外层持有。
struct PngWriter {
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop   info{};
    ~PngWriter() { png_destroy_write_struct(&png, &info); }
    template <class Rows> bool Write(HANDLE file, int width, int height, Rows emit) {
        if (!png || setjmp(png_jmpbuf(png)))
            return false;
        info = png_create_info_struct(png);
        if (!info)
            return false;
        png_set_write_fn(
            png, file,
            [](png_structp writer, png_bytep bytes, png_size_t n) {
                if (n > MAXDWORD || !WriteAll(png_get_io_ptr(writer), bytes, (DWORD)n))
                    png_error(writer, "PNG write failed");
            },
            nullptr);
        png_set_IHDR(png, info, width, height, 8, PNG_COLOR_TYPE_RGB, 0, 0, 0);
        png_set_filter(png, 0, PNG_FILTER_SUB);
        png_set_compression_level(png, 3);
        png_set_compression_mem_level(png, 7);
        png_write_info(png, info);
        png_set_bgr(png);
        if (!emit(png))
            return false;
        png_write_end(png, info);
        return true;
    }
};
static bool EncodeDesktop(HANDLE file, const std::vector<Monitor>& monitors, RECT bounds) {
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0 || width > 30000 || height > 30000)
        return false;
    // 优先减少跨屏拷贝次数，设置页占用较高时缩小条带，给编码器和界面留出余量。
    int                     stride = (width * 3 + 3) & ~3;
    constexpr SIZE_T        budget = 6 * 1024 * 1024;
    auto                    used   = NativeResources::Read().privateWorking;
    int                     rows   = std::clamp(int((budget - std::min(used, budget)) / stride), 1, 128);
    NativeHandles::ScreenDC desktop;
    NativeHandles::MemoryDC memory(desktop);
    if (!desktop || !memory)
        return false;
    void*                    pixels = nullptr;
    NativeHandles::GdiObject bitmap(NativeHandles::Dib(desktop, width, rows, 24, &pixels));
    if (!bitmap || !pixels)
        return false;
    NativeHandles::Selection selected(memory, bitmap);
    if (!selected.Valid())
        return false;
    auto saved = PngWriter{}.Write(file, width, height, [&](png_structp png) {
        SampleCapture();
        for (int y = 0; y < height; y += rows) {
            int count = std::min(rows, height - y);
            memset(pixels, 0, stride * count);
            RECT strip{bounds.left, bounds.top + y, bounds.right, bounds.top + y + count};
            for (const auto& monitor : monitors) {
                RECT part;
                if (!IntersectRect(&part, &strip, &monitor.rect))
                    continue;
                if (!BitBlt(memory, part.left - strip.left, part.top - strip.top, part.right - part.left, part.bottom - part.top, desktop, part.left,
                            part.top, SRCCOPY | CAPTUREBLT))
                    return false;
            }
            GdiFlush();
            for (int row = 0; row < count; ++row)
                png_write_row(png, static_cast<unsigned char*>(pixels) + row * stride);
            if (y == 0 || y + rows >= height)
                SampleCapture();
        }
        return true;
    });
    SampleCapture();
    return saved;
}
// 文件完整关闭后才发布 .png，重名时只重试改名，不重复截图。
static bool SavePng(const std::wstring& stem, const std::vector<Monitor>& monitors, RECT bounds, std::wstring& path) {
    TraySupport::PendingFile image;
    if (!image.Create(stem, [&](HANDLE file) { return EncodeDesktop(file, monitors, bounds); }))
        return false;
    for (unsigned n = 1; n <= 10000; ++n) {
        path = stem + (n == 1 ? L"" : L"_" + std::to_wstring(n)) + L".png";
        if (image.Commit(path, false))
            return true;
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS)
            break;
    }
    return false;
}
static std::wstring Capture(const Preferences& s) {
    auto started = GetTickCount64();
    capturePeak  = 0;
    if (!DesktopAvailable()) {
        Log(L"SKIP desktop locked or unavailable");
        return {};
    }
    std::vector<Monitor> monitors;
    EnumDisplayMonitors(nullptr, nullptr, MonitorProc, (LPARAM)&monitors);
    if (monitors.empty())
        return {};
    RECT bounds = monitors[0].rect;
    for (auto& m : monitors)
        UnionRect(&bounds, &bounds, &m.rect);
    SYSTEMTIME t;
    GetLocalTime(&t);
    auto dir = s.directory + L"\\" + FormatName(L"yyyy-MM-dd", t), name = FormatName(s.format, t);
    if (name.empty() || !MakeDirectories(dir)) {
        Log(L"CAPTURE ERROR 目录或文件名格式无效");
        return {};
    }
    std::wstring path;
    if (!SavePng(dir + L"\\" + name, monitors, bounds, path)) {
        Log(L"CAPTURE ERROR cannot save PNG win32=" + std::to_wstring(GetLastError()));
        return {};
    }
    std::wstring json = L"{\"file\":" + Json(path) + L",\"width\":" + std::to_wstring(bounds.right - bounds.left) + L",\"height\":" +
                        std::to_wstring(bounds.bottom - bounds.top) + L",\"capturePeakPrivateWorkingSetBytes\":" +
                        std::to_wstring(capturePeak.load()) + L",\"monitors\":[";
    for (size_t i = 0; i < monitors.size(); i++) {
        auto& m = monitors[i];
        if (i)
            json += L",";
        json += L"{\"name\":" + Json(m.name) + L",\"primary\":" + (m.primary ? L"true" : L"false") + L",\"left\":" + std::to_wstring(m.rect.left) +
                L",\"top\":" + std::to_wstring(m.rect.top) + L",\"width\":" + std::to_wstring(m.rect.right - m.rect.left) + L",\"height\":" +
                std::to_wstring(m.rect.bottom - m.rect.top) + L"}";
    }
    TraySupport::SaveText(AppPaths::Data(root) + L"\\last-capture.json",
                          json + L"],\"durationMs\":" + std::to_wstring(GetTickCount64() - started) + L"}");
    Log(L"SAVED " + path + L" native-streaming monitors=" + std::to_wstring(monitors.size()) + L" size=" +
        std::to_wstring(bounds.right - bounds.left) + L"x" + std::to_wstring(bounds.bottom - bounds.top) + L" durationMs=" +
        std::to_wstring(GetTickCount64() - started));
    return path;
}
#ifdef NATIVE_TEST_BUILD
static bool (*testCapture)(const Preferences&) = nullptr;
#endif
static DWORD WINAPI Worker(void*) {
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL))
        Log(L"ERROR SetThreadPriority win32=" + std::to_wstring(GetLastError()));
#ifdef NATIVE_TEST_BUILD
    bool ok = testCapture ? testCapture(pending) : !Capture(pending).empty();
#else
    bool ok = !Capture(pending).empty();
#endif
    Log(L"WORKER done success=" + std::to_wstring(ok) + L" message=" + std::to_wstring(IntegratedDone));
    if (!PostMessageW(mainWindow, IntegratedDone, ok, 0)) {
        Log(L"ERROR completion PostMessage win32=" + std::to_wstring(GetLastError()));
        busy = false;
    }
    return 0;
}
void QueueCapture() {
    // 直到收到完成消息才接受下次截图；工作线程只读排队时的参数快照。
    if (stopRequested || locked || busy.exchange(true))
        return Log(L"SKIP stopping=" + std::to_wstring(stopRequested) + L" locked=" + std::to_wstring(locked) + L" busy=" +
                   std::to_wstring(busy.load()));
    Log(L"QUEUED");
    pending = settings;
    worker  = CreateThread(nullptr, 256 * 1024, Worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!worker) {
        DWORD error      = GetLastError();
        busy             = false;
        completionStatus = L"截图线程启动失败";
        Log(L"ERROR CreateThread win32=" + std::to_wstring(error));
    }
}
#ifdef NATIVE_TEST_BUILD
static void (*testOpenFolder)(const std::wstring&) = nullptr;
#endif
void OpenFolder() {
    // 首次截图前默认目录可能尚未创建，先确保目标存在，避免 Explorer 打开其他位置。
    if (!MakeDirectories(settings.directory)) {
        Log(L"ERROR cannot open capture directory win32=" + std::to_wstring(GetLastError()));
        MessageBoxW(mainWindow, L"截图目录无法创建，请检查保存位置和目录权限。", L"打开保存目录", MB_ICONERROR);
        return;
    }
#ifdef NATIVE_TEST_BUILD
    if (testOpenFolder) {
        testOpenFolder(settings.directory);
        return;
    }
#endif
    ShellExecuteW(mainWindow, L"open", settings.directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
void Initialize(HWND owner, const std::wstring& directory, const Config::Node& options) {
    if (!mainWindow) {
        mainWindow    = owner;
        stopRequested = false;
        locked        = WTSRegisterSessionNotification(owner, NOTIFY_FOR_THIS_SESSION) && DesktopState::Current().locked;
        root          = directory;
        AppPaths::EnsureData(root);
    }
    settings = ReadPreferences(options);
    Reschedule();
    Log(L"START integrated capture; locked=" + std::to_wstring(locked) + L" fileFormat=" + settings.format + L" output=" + settings.directory);
}
void Reload(const Config::Node& options) {
    auto next = ReadPreferences(options);
    if (next != settings)
        api.apply(next);
}
bool IsBusy() {
    return busy.load();
}
static bool StagePreferences(const Preferences& value, Config::Node& options, std::wstring& error) {
    error.clear();
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (!ValidInterval(value.intervalMinutes))
        return TraySupport::Fail(error, L"截图间隔请输入 1 到 1440 分钟。");
    if (value.directory.size() < 3 || (value.directory[1] != L':' && value.directory.compare(0, 2, L"\\\\") != 0) ||
        FormatName(value.format, now).empty())
        return TraySupport::Fail(error, L"请输入完整保存路径，以及 HH-mm、HH-mm-ss 等文件名格式。");
    if (value.directory.find_first_of(L"\r\n") != std::wstring::npos || value.format.find_first_of(L"\r\n") != std::wstring::npos ||
        !MakeDirectories(value.directory))
        return TraySupport::Fail(error, L"截图目录或设置无效。");
    options.Set(L"output_directory", TraySupport::RelativeTo(root, value.directory));
    options.Set(L"file_name_format", value.format);
    options.Set(L"interval_minutes", std::to_wstring(value.intervalMinutes));
    return true;
}
// Windows 计时器会重复触发，每次按当地时间重新计算下一个边界，避免累积漂移。
static UINT DelayUntil(ULONGLONG now, ULONGLONG target) {
    return target > now ? (UINT)((target - now + 9999) / 10000) : USER_TIMER_MINIMUM;
}
void Reschedule(ULONGLONG now) {
    nextTime = Next(now);
    if (!mainWindow)
        return;
    KillTimer(mainWindow, IntegratedTimer);
    if (!stopRequested && !locked && !paused && !SetTimer(mainWindow, IntegratedTimer, DelayUntil(now, nextTime), nullptr))
        Log(L"ERROR SetTimer win32=" + std::to_wstring(GetLastError()));
}
void OnTimer(ULONGLONG now) {
    // 已排队的旧 WM_TIMER 可能晚于暂停、改配置或锁屏消息抵达。
    if (stopRequested || paused || locked)
        return;
    bool due = now >= nextTime && now - nextTime <= 100000000ULL;
    Reschedule(now);
    if (due)
        QueueCapture();
}
void OnSessionChange(WPARAM event) {
    if (event == WTS_SESSION_LOCK || event == WTS_SESSION_UNLOCK) {
        locked = event == WTS_SESSION_LOCK;
        Reschedule();
    }
}
void OnCompletion(bool success) {
    JoinWorker();
    busy = false;
    wchar_t stamp[30]{};
    GetTimeFormatEx(LOCALE_NAME_INVARIANT, 0, nullptr, L"HH':'mm':'ss", stamp, std::size(stamp));
    completionStatus = success ? L"已保存 " + std::wstring(stamp) : L"截图失败，请查看日志";
    Log(L"COMPLETE received success=" + std::to_wstring(success) + L" sampledPrivateWorkingSetPeak=" + std::to_wstring(capturePeak.load()));
}
void PrepareStop() {
    stopRequested = true;
    KillTimer(mainWindow, IntegratedTimer);
}
std::wstring NextStatus(bool menu) {
    if (paused || locked)
        return paused ? L"定时截图已暂停" : L"锁屏暂停截图";
    SYSTEMTIME t = FromTicks(nextTime);
    wchar_t    status[80];
    swprintf_s(status, menu ? L"下次截图：%02u:%02u（每 %u 分钟）" : L"下次截图 %02u:%02u", t.wHour, t.wMinute, settings.intervalMinutes);
    return status;
}
static std::wstring StatusText(bool compact) {
    if (!mainWindow)
        return L"定时截图尚未初始化";
    auto state = busy ? L"正在截图…" : NextStatus(false);
    if (compact)
        return state + L"\r\n" + (completionStatus.find(L"失败") != std::wstring::npos ? L"截图失败" : completionStatus);
    return state + L" · " + completionStatus;
}
bool IsPaused() {
    return paused;
}
void TogglePause() {
    paused = !paused;
    Reschedule();
}
void Shutdown() {
    JoinWorker();
    WTSUnRegisterSessionNotification(mainWindow);
    KillTimer(mainWindow, IntegratedTimer);
    mainWindow = nullptr;
}
const CaptureApi api{[] { return settings; }, StagePreferences,
                     [](const Preferences& next) {
                         settings = next;
                         Reschedule();
                     },
                     StatusText, [] { return capturePeak.load(); }};
} // namespace CaptureTimer
