// 截图实现：按当天零点对齐间隔、按天保存、多屏条带读取和 PNG 编码。
// 宿主通过 CaptureTimer.h 调用；只在实际截图时创建临时工作线程。
#include "../common/Win32.h"

#include "../common/AppPaths.h"
#include "../common/DebugLog.h"
#include "../common/NativeHandles.h"
#include "../common/NativeResources.h"
#include "../config/PortableMigration.h"
#include "CaptureTimer.h"
#include <atomic>
#include <string_view>
#include <wtsapi32.h>
#include <zlib.h>

namespace CaptureTimer {
static Preferences         settings;
static std::wstring        root;
static HWND                mainWindow = nullptr;
static std::atomic<bool>   busy(false);
static std::atomic<SIZE_T> capturePeak(0);
static bool                paused = false, locked = false, stopRequested = false;
static ULONGLONG           nextTime         = 0;
static std::wstring        completionStatus = L"尚未截图";
using TraySupport::Json;
using TraySupport::Number;
using TraySupport::WriteAll;
static std::wstring JsonValue(const std::wstring& s, const wchar_t* key) {
    auto p = s.find(L"\"" + std::wstring(key) + L"\"");
    if (p == s.npos || (p = s.find(L':', p)) == s.npos || (p = s.find(L'"', p)) == s.npos)
        return {};
    std::wstring r;
    for (++p; p < s.size(); p++) {
        wchar_t c = s[p];
        if (c == L'"')
            return r;
        if (c == L'\\' && p + 1 < s.size()) {
            c = s[++p];
            if (c == L'n')
                c = L'\n';
            else if (c == L'r')
                c = L'\r';
            else if (c == L't')
                c = L'\t';
            else if (c == L'u' && p + 4 < s.size()) {
                std::wstring hex = s.substr(p + 1, 4);
                c                = (wchar_t)wcstoul(hex.c_str(), nullptr, 16);
                p += 4;
            }
        }
        r += c;
    }
    return L"";
}
static void Log(const std::wstring& message) {
    DebugLog::Write(L"CAPTURE " + message);
}
static bool MakeDirectories(const std::wstring& p) {
    if (p.empty())
        return false;
    DWORD a = GetFileAttributesW(p.c_str());
    if (a != INVALID_FILE_ATTRIBUTES)
        return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    size_t slash = p.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 2 && !MakeDirectories(p.substr(0, slash)))
        return false;
    return CreateDirectoryW(p.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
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
    if (r.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos)
        return L"";
    for (wchar_t c : r)
        if (c < 32)
            return L"";
    std::wstring stem = r.substr(0, r.find(L'.'));
    if (!stem.empty())
        CharUpperBuffW(&stem[0], stem.size());
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        ((stem.size() == 4) && (stem.substr(0, 3) == L"COM" || stem.substr(0, 3) == L"LPT") && stem[3] >= L'1' && stem[3] <= L'9'))
        return L"";
    return r;
}
static std::wstring CaptureSection(const Preferences& value) {
    auto directory = TraySupport::RelativeTo(root, value.directory);
    return L"[Capture]\nOutputDirectory=" + directory + L"\nFileNameFormat=" + value.format + L"\nIntervalMinutes=" + Number(value.intervalMinutes) +
           L"\n";
}
static std::wstring ConvertLegacy(const std::wstring& json) {
    Preferences old;
    old.directory = JsonValue(json, L"OutputDirectory");
    auto format   = JsonValue(json, L"FileNameFormat");
    auto at       = json.find(L"\"IntervalMinutes\"");
    if (!json.empty() && (json.find(L'}') == json.npos || (old.directory.empty() && format.empty() && at == json.npos)))
        return {};
    if (at != json.npos && (at = json.find(L':', at + 17)) != json.npos) {
        auto     begin = json.find_first_not_of(L" \r\n\t", at + 1);
        wchar_t* end   = nullptr;
        auto     value = begin == json.npos ? 0UL : wcstoul(json.c_str() + begin, &end, 10);
        while (end && iswspace(*end))
            ++end;
        if (end && iswdigit(json[begin]) && (*end == L',' || *end == L'}') && ValidInterval(value))
            old.intervalMinutes = value;
        else
            Log(L"CONFIG invalid IntervalMinutes; using 10");
    }
    if (old.directory.empty())
        old.directory = L"Captures";
    if (!format.empty())
        old.format = format;
    if (old.directory.find_first_of(L"\r\n") != json.npos || old.format.find_first_of(L"\r\n") != json.npos)
        return {};
    return CaptureSection(old);
}
static void Load(const std::wstring& text) {
    auto        fields = PortableIni::Section(text, L"[capture]");
    Preferences next;
    next.directory = fields[L"outputdirectory"];
    if (next.directory.empty())
        next.directory = L"Captures";
    if (next.directory.find(L"\\\\") != 0 && !(next.directory.size() > 1 && next.directory[1] == L':'))
        next.directory = root + L"\\" + next.directory;
    if (!fields[L"filenameformat"].empty())
        next.format = fields[L"filenameformat"];
    auto interval = fields[L"intervalminutes"];
    if (!interval.empty() && interval.find_first_not_of(L"0123456789") == std::wstring::npos) {
        auto minutes = wcstoul(interval.c_str(), nullptr, 10);
        if (ValidInterval(minutes))
            next.intervalMinutes = minutes;
    }
    settings = std::move(next);
}
// 锁屏期间重启收不到之前的锁屏通知，输入桌面也可能仍名为 Default。
static bool SessionLocked() {
    LPWSTR data  = nullptr;
    DWORD  bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx, &data, &bytes))
        return false;
    auto* info   = reinterpret_cast<const WTSINFOEXW*>(data);
    bool  result = bytes >= sizeof(*info) && info->Level == 1 && info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
    WTSFreeMemory(data);
    return result;
}
static bool DesktopAvailable() {
    if (SessionLocked())
        return false;
    HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!d)
        return false;
    wchar_t name[128];
    DWORD   n;
    bool    ok = GetUserObjectInformationW(d, UOI_NAME, name, sizeof(name), &n) && _wcsicmp(name, L"Default") == 0;
    CloseDesktop(d);
    return ok;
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
    SIZE_T n = NativeResources::Read().privateWorking, old = capturePeak.load();
    while (n > old && !capturePeak.compare_exchange_weak(old, n)) {
    };
}

class PngWriter {
    HANDLE                     file;
    z_stream                   stream = {};
    bool                       ready  = false;
    std::vector<unsigned char> output, filtered;
    bool                       Chunk(const char* type, const unsigned char* data, unsigned size) {
        uint32_t length = _byteswap_ulong(size);
        auto     crc    = crc32(0, (const Bytef*)type, 4);
        if (size)
            crc = crc32(crc, data, size);
        uint32_t      tail = _byteswap_ulong(crc);
        unsigned char header[8];
        memcpy(header, &length, 4);
        memcpy(header + 4, type, 4);
        return WriteAll(file, header, 8) && (!size || WriteAll(file, data, size)) && WriteAll(file, &tail, 4);
    }
    bool Compress(int flush) {
        // 多行共用同一输出块，填满或结束时才写 IDAT。
        for (;;) {
            int result = deflate(&stream, flush);
            if (result != Z_OK && result != Z_STREAM_END)
                return false;
            if (!stream.avail_out || result == Z_STREAM_END) {
                unsigned n = output.size() - stream.avail_out;
                if (n && !Chunk("IDAT", output.data(), n))
                    return false;
                stream.next_out  = output.data();
                stream.avail_out = output.size();
            }
            if (result == Z_STREAM_END || (flush == Z_NO_FLUSH && !stream.avail_in))
                return true;
        }
    }

  public:
    PngWriter(HANDLE f) : file(f), output(32768) {}
    ~PngWriter() {
        if (ready)
            deflateEnd(&stream);
    }
    bool Begin(int width, int height) {
        const unsigned char magic[]      = {137, 80, 78, 71, 13, 10, 26, 10};
        unsigned char       header[13]   = {};
        uint32_t            dimensions[] = {_byteswap_ulong(width), _byteswap_ulong(height)};
        memcpy(header, dimensions, sizeof(dimensions));
        header[8] = 8;
        header[9] = 2; // 8 位 RGB
        if (!WriteAll(file, magic, 8) || !Chunk("IHDR", header, sizeof(header)))
            return false;
        filtered.resize((size_t)width * 3 + 1);
        if (deflateInit2(&stream, 3, Z_DEFLATED, 15, 7, Z_DEFAULT_STRATEGY) != Z_OK)
            return false;
        stream.next_out  = output.data();
        stream.avail_out = output.size();
        ready            = true;
        return true;
    }
    bool Row(const unsigned char* bgr, int width) {
        filtered[0] = 1;
        auto dst    = filtered.data() + 1;
        for (int x = 0; x < width; ++x, bgr += 3)
            for (int c : {2, 1, 0})
                *dst++ = bgr[c] - (x ? bgr[c - 3] : 0);
        stream.next_in  = filtered.data();
        stream.avail_in = filtered.size();
        return Compress(Z_NO_FLUSH);
    }
    bool Finish() {
        stream.next_in  = nullptr;
        stream.avail_in = 0;
        return Compress(Z_FINISH) && Chunk("IEND", nullptr, 0);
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
    bool ok = true;
    {
        PngWriter writer(file);
        ok = writer.Begin(width, height);
        SampleCapture();
        for (int y = 0; ok && y < height; y += rows) {
            int count = std::min(rows, height - y);
            memset(pixels, 0, stride * count);
            RECT strip = {bounds.left, bounds.top + y, bounds.right, bounds.top + y + count};
            for (auto& monitor : monitors) {
                RECT intersect;
                if (IntersectRect(&intersect, &strip, &monitor.rect))
                    if (!BitBlt(memory, intersect.left - bounds.left, intersect.top - strip.top, intersect.right - intersect.left,
                                intersect.bottom - intersect.top, desktop, intersect.left, intersect.top, SRCCOPY | CAPTUREBLT)) {
                        ok = false;
                        break;
                    }
            }
            GdiFlush();
            for (int row = 0; ok && row < count; row++)
                ok = writer.Row((unsigned char*)pixels + row * stride, width);
            if (y == 0 || y + rows >= height)
                SampleCapture();
        }
        if (ok)
            ok = writer.Finish();
        SampleCapture();
    }
    return ok;
}
// 文件完整关闭后才发布 .png，重名时只重试改名，不重复截图。
static bool SavePng(const std::wstring& stem, const std::vector<Monitor>& monitors, RECT bounds, std::wstring& path) {
    TraySupport::PendingFile image;
    if (!image.Create(stem, [&](HANDLE file) { return EncodeDesktop(file, monitors, bounds); }))
        return false;
    for (unsigned n = 1; n <= 10000; ++n) {
        path = stem + (n == 1 ? L"" : L"_" + Number(n)) + L".png";
        if (image.Commit(path, false))
            return true;
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS)
            break;
    }
    return false;
}
static bool Capture(const Preferences& s) {
    auto started = GetTickCount64();
    capturePeak  = 0;
    if (!DesktopAvailable()) {
        Log(L"SKIP desktop locked or unavailable");
        return false;
    }
    std::vector<Monitor> monitors;
    EnumDisplayMonitors(nullptr, nullptr, MonitorProc, (LPARAM)&monitors);
    if (monitors.empty())
        return false;
    RECT bounds = monitors[0].rect;
    for (auto& m : monitors)
        UnionRect(&bounds, &bounds, &m.rect);
    SYSTEMTIME t;
    GetLocalTime(&t);
    auto dir = s.directory + L"\\" + FormatName(L"yyyy-MM-dd", t), name = FormatName(s.format, t);
    if (name.empty() || !MakeDirectories(dir)) {
        Log(L"CAPTURE ERROR 目录或文件名格式无效");
        return false;
    }
    std::wstring path;
    if (!SavePng(dir + L"\\" + name, monitors, bounds, path)) {
        Log(L"CAPTURE ERROR cannot save PNG win32=" + Number(GetLastError()));
        return false;
    }
    std::wstring json = L"{\"file\":" + Json(path) + L",\"width\":" + Number(bounds.right - bounds.left) + L",\"height\":" +
                        Number(bounds.bottom - bounds.top) + L",\"capturePeakPrivateWorkingSetBytes\":" + Number(capturePeak.load()) +
                        L",\"monitors\":[";
    for (size_t i = 0; i < monitors.size(); i++) {
        auto& m = monitors[i];
        if (i)
            json += L",";
        json += L"{\"name\":" + Json(m.name) + L",\"primary\":" + (m.primary ? L"true" : L"false") + L",\"left\":" + Number(m.rect.left) +
                L",\"top\":" + Number(m.rect.top) + L",\"width\":" + Number(m.rect.right - m.rect.left) + L",\"height\":" +
                Number(m.rect.bottom - m.rect.top) + L"}";
    }
    PortableIni::Save(AppPaths::Data(root) + L"\\last-capture.json", json + L"],\"durationMs\":" + Number(GetTickCount64() - started) + L"}");
    Log(L"SAVED " + path + L" native-streaming monitors=" + Number(monitors.size()) + L" size=" + Number(bounds.right - bounds.left) + L"x" +
        Number(bounds.bottom - bounds.top) + L" durationMs=" + Number(GetTickCount64() - started));
    return true;
}
#ifdef NATIVE_TEST_BUILD
static bool (*testCapture)(const Preferences&) = nullptr;
#endif
static DWORD WINAPI Worker(void* p) {
    // Keep PNG encoding behind foreground work without lowering tray UI priority.
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL))
        Log(L"ERROR SetThreadPriority win32=" + Number(GetLastError()));
    Preferences* s = (Preferences*)p;
#ifdef NATIVE_TEST_BUILD
    bool ok = testCapture ? testCapture(*s) : Capture(*s);
#else
    bool ok = Capture(*s);
#endif
    delete s;
    Log(L"WORKER done success=" + Number(ok) + L" message=" + Number(IntegratedDone));
    if (!PostMessageW(mainWindow, IntegratedDone, ok, 0)) {
        Log(L"ERROR completion PostMessage win32=" + Number(GetLastError()));
        busy = false;
    }
    return 0;
}
void QueueCapture() {
    // busy.exchange 防止手动和定时任务重叠；Preferences 副本由 Worker 负责释放。
    if (stopRequested || locked || busy.exchange(true)) {
        Log(L"SKIP stopping=" + Number(stopRequested) + L" locked=" + Number(locked) + L" busy=" + Number(busy.load()));
        return;
    }
    Log(L"QUEUED");
    Preferences* s      = new Preferences(settings);
    HANDLE       thread = CreateThread(nullptr, 256 * 1024, Worker, s, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread)
        CloseHandle(thread);
    else {
        DWORD error = GetLastError();
        delete s;
        busy             = false;
        completionStatus = L"截图线程启动失败";
        Log(L"ERROR CreateThread win32=" + Number(error));
    }
}
#ifdef NATIVE_TEST_BUILD
static void (*testOpenFolder)(const std::wstring&) = nullptr;
#endif
void OpenFolder() {
    // 首次截图前默认目录可能尚未创建，先确保目标存在，避免 Explorer 打开其他位置。
    if (!MakeDirectories(settings.directory)) {
        Log(L"ERROR cannot open capture directory win32=" + Number(GetLastError()));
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
static bool initialized = false;
void        Initialize(HWND owner, const std::wstring& directory, std::wstring text) {
    if (initialized)
        return;
    initialized   = true;
    mainWindow    = owner;
    stopRequested = false;
    locked        = WTSRegisterSessionNotification(owner, NOTIFY_FOR_THIS_SESSION) && SessionLocked();
    root          = directory;
    AppPaths::EnsureData(root);
    if (!PortableIni::Migrate(root, ConvertLegacy, text))
        Log(L"CONFIG migration incomplete; check legacy files and groups.ini");
    Load(text);
    Reschedule();
    Log(L"START integrated capture; locked=" + Number(locked) + L" fileFormat=" + settings.format + L" output=" + settings.directory);
}
bool IsBusy() {
    return busy.load();
}
Preferences GetPreferences() {
    return settings;
}
SIZE_T PeakPrivateWorkingSet() {
    return capturePeak.load();
}
bool StagePreferences(const Preferences& value, std::wstring& text, std::wstring& error) {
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
    text = PortableIni::Replace(text, {L"[capture]"}, CaptureSection(value));
    return true;
}
void ApplyPreferences(const Preferences& value) {
    settings = value;
    Reschedule();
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
        Log(L"ERROR SetTimer win32=" + Number(GetLastError()));
}
void ReloadPreferences(const std::wstring& text) {
    if (initialized) {
        Load(text);
        Reschedule();
    }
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
    busy = false;
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t stamp[30];
    swprintf_s(stamp, L"%02u:%02u:%02u", now.wHour, now.wMinute, now.wSecond);
    completionStatus = success ? L"已保存 " + std::wstring(stamp) : L"截图失败，请查看日志";
    Log(L"COMPLETE received success=" + Number(success) + L" sampledPrivateWorkingSetPeak=" + Number(capturePeak.load()));
}
void PrepareStop() {
    stopRequested = true;
    KillTimer(mainWindow, IntegratedTimer);
}
std::wstring StatusText(bool compact) {
    if (!initialized)
        return L"定时截图尚未初始化";
    SYSTEMTIME t = FromTicks(nextTime);
    wchar_t    stamp[30];
    swprintf_s(stamp, L"%02u:%02u", t.wHour, t.wMinute);
    std::wstring state = busy ? L"正在截图…" : paused ? L"定时截图已暂停" : locked ? L"锁屏暂停截图" : L"下次截图 " + std::wstring(stamp);
    if (compact)
        return state + L"\r\n" + (completionStatus.find(L"失败") != std::wstring::npos ? L"截图失败" : completionStatus);
    return state + L" · " + completionStatus;
}
void AddMenu(HMENU parent) {
    HMENU      submenu = CreatePopupMenu();
    SYSTEMTIME t       = FromTicks(nextTime);
    wchar_t    status[80];
    swprintf_s(status, L"下次截图：%02u:%02u（每 %u 分钟）", t.wHour, t.wMinute, settings.intervalMinutes);
    AppendMenuW(submenu, MF_STRING | MF_DISABLED, 0, paused ? L"定时截图已暂停" : locked ? L"锁屏暂停截图" : status);
    AppendMenuW(submenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(submenu, MF_STRING, CaptureNowCommand, L"立即截图");
    AppendMenuW(submenu, MF_STRING | (paused ? MF_CHECKED : 0), PauseCommand, L"暂停定时截图");
    AppendMenuW(submenu, MF_STRING, SettingsCommand, L"设置保存目录和文件名…");
    AppendMenuW(submenu, MF_STRING, ResourcesCommand, L"截图资源占用");
    AppendMenuW(submenu, MF_STRING, FolderCommand, L"打开截图目录");
    AppendMenuW(parent, MF_POPUP, (UINT_PTR)submenu, L"定时截图");
}
void TogglePause() {
    paused = !paused;
    Reschedule();
}
void Shutdown() {
    WTSUnRegisterSessionNotification(mainWindow);
    KillTimer(mainWindow, IntegratedTimer);
    initialized = false;
}
} // namespace CaptureTimer
