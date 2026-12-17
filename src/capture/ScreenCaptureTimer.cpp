// 截图实现：按当天零点对齐间隔、按天保存、多屏条带读取和 PNG 编码。
// 宿主通过 CaptureTimer.h 调用；只在实际截图时创建临时工作线程。
#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <wtsapi32.h>
#include <zlib.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>
#include "../common/DebugLog.h"
#include "CaptureTimer.h"
#include "../config/PortableMigration.h"
#include "../common/NativeResources.h"
#include "../common/NativeHandles.h"
#include "../common/AppPaths.h"

namespace CaptureTimer {

static const UINT IntegratedTimer = WM_APP + 30, IntegratedDone = WM_APP + 31;
static Preferences settings;
static std::wstring root, lastError;
static HWND mainWindow = nullptr;
static std::atomic<bool> busy(false);
static std::atomic<SIZE_T> capturePeak(0);
static bool paused = false, locked = false, stopRequested = false;
static ULONGLONG nextTime = 0;
static std::wstring completionStatus = L"尚未截图";

static bool WriteAll(HANDLE h, const void *p, DWORD n) {
    DWORD wrote = 0;
    return WriteFile(h, p, n, &wrote, nullptr) && wrote == n;
}
static std::wstring Json(const std::wstring &s) {
    std::wstring r = L"\"";
    for (auto c : s) {
        if (c == L'\\' || c == L'"') {
            r += L'\\';
            r += c;
        } else if (c == L'\r')
            r += L"\\r";
        else if (c == L'\n')
            r += L"\\n";
        else if (c == L'\t')
            r += L"\\t";
        else
            r += c;
    }
    return r + L"\"";
}
static std::wstring JsonValue(const std::wstring &s, const wchar_t *key) {
    size_t p = s.find(L"\"" + std::wstring(key) + L"\"");
    if (p == std::wstring::npos)
        return L"";
    p = s.find(L':', p);
    if (p == std::wstring::npos)
        return L"";
    p = s.find(L'"', p);
    if (p == std::wstring::npos)
        return L"";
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
                c = (wchar_t)wcstoul(hex.c_str(), nullptr, 16);
                p += 4;
            }
        }
        r += c;
    }
    return L"";
}
static void Log(const std::wstring &message) {
    DebugLog::Write(L"CAPTURE " + message);
}
static bool MakeDirectories(const std::wstring &p) {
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
static ULONGLONG Ticks(const SYSTEMTIME &t) {
    FILETIME f;
    if (!SystemTimeToFileTime(&t, &f))
        return 0;
    ULARGE_INTEGER u;
    u.LowPart = f.dwLowDateTime;
    u.HighPart = f.dwHighDateTime;
    return u.QuadPart;
}
static SYSTEMTIME FromTicks(ULONGLONG n) {
    ULARGE_INTEGER u;
    u.QuadPart = n;
    FILETIME f = {u.LowPart, u.HighPart};
    SYSTEMTIME t = {};
    FileTimeToSystemTime(&f, &t);
    return t;
}
static ULONGLONG Now() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return Ticks(t);
}
static bool ValidInterval(unsigned minutes) {
    return minutes >= 1 && minutes <= 1440;
}
static ULONGLONG Next(ULONGLONG ticks) {
    SYSTEMTIME t = FromTicks(ticks);
    unsigned minutes = t.wHour * 60 + t.wMinute;
    unsigned interval = ValidInterval(settings.intervalMinutes) ? settings.intervalMinutes : 10;
    unsigned next = (minutes / interval + 1) * interval;
    // 每天从当地零点重新对齐；间隔不整除一天时，最后一段止于次日零点。
    t.wMilliseconds = 0;
    t.wSecond = 0;
    t.wMinute = t.wHour = 0;
    return Ticks(t) + std::min(next, 1440u) * 60ULL * 10000000ULL;
}
static std::wstring FormatName(const std::wstring &format, const SYSTEMTIME &t) {
    const std::wstring f = format.empty() ? L"HH-mm" : format;
    std::wstring r;
    for (size_t i = 0; i < f.size();) {
        wchar_t c = f[i];
        size_t end = i + 1;
        while (end < f.size() && f[end] == c)
            end++;
        int n = (int)(end - i), value = -1;
        if (c == L'y')
            value = t.wYear;
        else if (c == L'M')
            value = t.wMonth;
        else if (c == L'd')
            value = t.wDay;
        else if (c == L'H')
            value = t.wHour;
        else if (c == L'h')
            value = t.wHour % 12 ? t.wHour % 12 : 12;
        else if (c == L'm')
            value = t.wMinute;
        else if (c == L's')
            value = t.wSecond;
        else if (c == L'f')
            value = t.wMilliseconds;
        if (value >= 0) {
            wchar_t b[32];
            int width = std::min(6, n);
            if (c == L'y' && n == 2)
                value %= 100;
            if (c == L'f') {
                width = std::min(3, n);
                if (n == 1)
                    value /= 100;
                else if (n == 2)
                    value /= 10;
            }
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
        ((stem.size() == 4) && (stem.substr(0, 3) == L"COM" || stem.substr(0, 3) == L"LPT") &&
         stem[3] >= L'1' && stem[3] <= L'9'))
        return L"";
    return r;
}
static Preferences LegacySettings(const std::wstring &text) {
    Preferences settings;
    settings.directory = JsonValue(text, L"OutputDirectory");
    settings.format = JsonValue(text, L"FileNameFormat");
    settings.intervalMinutes = 10;
    size_t intervalAt = text.find(L"\"IntervalMinutes\"");
    if (intervalAt != std::wstring::npos) {
        size_t colon = text.find(L':', intervalAt + 17);
        if (colon != std::wstring::npos) {
            const wchar_t *begin = text.c_str() + colon + 1;
            while (iswspace(*begin))
                ++begin;
            wchar_t *end = nullptr;
            unsigned long value = wcstoul(begin, &end, 10);
            while (end && iswspace(*end))
                ++end;
            if (*begin >= L'0' && *begin <= L'9' && end != begin && end &&
                (*end == L',' || *end == L'}') && value <= 1440 && ValidInterval(value))
                settings.intervalMinutes = (unsigned)value;
            else
                Log(L"CONFIG invalid IntervalMinutes; using 10");
        }
    }
    if (settings.directory.empty())
        settings.directory = root + L"\\Captures";
    if (settings.format.empty())
        settings.format = L"HH-mm";
    return settings;
}
static std::wstring CaptureSection(const Preferences &value) {
    auto directory = value.directory;
    auto prefix = root + L"\\";
    if (directory.size() > prefix.size() &&
        !_wcsnicmp(directory.c_str(), prefix.c_str(), prefix.size()))
        directory.erase(0, prefix.size());
    return L"[Capture]\nOutputDirectory=" + directory + L"\nFileNameFormat=" + value.format +
           L"\nIntervalMinutes=" + std::to_wstring(value.intervalMinutes) + L"\n";
}
static std::wstring ConvertLegacy(const std::wstring &json) {
    auto old = LegacySettings(json);
    if (old.directory.find_first_of(L"\r\n") != std::wstring::npos ||
        old.format.find_first_of(L"\r\n") != std::wstring::npos)
        return {};
    if (!json.empty() && (json.find(L'}') == std::wstring::npos ||
                          (JsonValue(json, L"OutputDirectory").empty() &&
                           JsonValue(json, L"FileNameFormat").empty() &&
                           json.find(L"\"IntervalMinutes\"") == std::wstring::npos)))
        return {};
    return CaptureSection(old);
}
static void Load(const std::wstring &text) {
    auto fields = PortableIni::Section(text, L"[capture]");
    Preferences next;
    next.directory = fields[L"outputdirectory"];
    if (next.directory.empty())
        next.directory = L"Captures";
    if (next.directory.find(L"\\\\") != 0 &&
        !(next.directory.size() > 1 && next.directory[1] == L':'))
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
static bool DesktopAvailable() {
    HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!d)
        return false;
    wchar_t name[128];
    DWORD n;
    bool ok = GetUserObjectInformationW(d, UOI_NAME, name, sizeof(name), &n) &&
              _wcsicmp(name, L"Default") == 0;
    CloseDesktop(d);
    return ok;
}
struct Monitor {
    RECT rect;
    bool primary;
    std::wstring name;
};
static BOOL CALLBACK MonitorProc(HMONITOR h, HDC, LPRECT, LPARAM p) {
    MONITORINFOEXW info = {};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(h, &info))
        ((std::vector<Monitor> *)p)
            ->push_back(
                {info.rcMonitor, (info.dwFlags & MONITORINFOF_PRIMARY) != 0, info.szDevice});
    return TRUE;
}
static void SampleCapture() {
    SIZE_T n = NativeResources::Read().privateWorking, old = capturePeak.load();
    while (n > old && !capturePeak.compare_exchange_weak(old, n)) {
    };
}

class PngWriter {
    HANDLE file;
    z_stream stream = {};
    bool ready = false;
    std::vector<unsigned char> output, filtered;
    static void Big(unsigned char *b, unsigned n) {
        b[0] = n >> 24;
        b[1] = n >> 16;
        b[2] = n >> 8;
        b[3] = n;
    }
    bool Chunk(const char *type, const unsigned char *data, unsigned size) {
        unsigned char header[8], tail[4];
        Big(header, size);
        memcpy(header + 4, type, 4);
        uLong crc = crc32(0, (const Bytef *)type, 4);
        if (size)
            crc = crc32(crc, data, size);
        Big(tail, crc);
        return WriteAll(file, header, 8) && (!size || WriteAll(file, data, size)) &&
               WriteAll(file, tail, 4);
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
                stream.next_out = output.data();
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
        const unsigned char magic[] = {137, 80, 78, 71, 13, 10, 26, 10};
        unsigned char header[13] = {};
        Big(header, width);
        Big(header + 4, height);
        header[8] = 8;
        header[9] = 2;
        if (!WriteAll(file, magic, 8) || !Chunk("IHDR", header, 13))
            return false;
        filtered.resize((size_t)width * 3 + 1);
        if (deflateInit2(&stream, 3, Z_DEFLATED, 15, 7, Z_DEFAULT_STRATEGY) != Z_OK)
            return false;
        stream.next_out = output.data();
        stream.avail_out = output.size();
        ready = true;
        return true;
    }
    bool Row(const unsigned char *bgr, int width) {
        filtered[0] = 1;
        unsigned char r = 0, g = 0, b = 0;
        auto dst = filtered.data() + 1;
        for (int x = 0; x < width; ++x, bgr += 3) {
            *dst++ = bgr[2] - r;
            *dst++ = bgr[1] - g;
            *dst++ = bgr[0] - b;
            r = bgr[2];
            g = bgr[1];
            b = bgr[0];
        }
        stream.next_in = filtered.data();
        stream.avail_in = filtered.size();
        return Compress(Z_NO_FLUSH);
    }
    bool Finish() {
        stream.next_in = nullptr;
        stream.avail_in = 0;
        return Compress(Z_FINISH) && Chunk("IEND", nullptr, 0);
    }
};
static bool EncodeDesktop(HANDLE file, const std::vector<Monitor> &monitors, RECT bounds) {
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0 || width > 30000 || height > 30000)
        return false;
    // 优先减少跨屏拷贝次数，设置页占用较高时缩小条带，给编码器和界面留出余量。
    int stride = (width * 3 + 3) & ~3;
    constexpr SIZE_T budget = 6 * 1024 * 1024;
    auto used = NativeResources::Read().privateWorking;
    int rows = std::clamp(int((budget - std::min(used, budget)) / stride), 1, 128);
    NativeHandles::ScreenDC desktop;
    NativeHandles::MemoryDC memory(desktop);
    if (!desktop || !memory)
        return false;
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -rows;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 24;
    info.bmiHeader.biCompression = BI_RGB;
    void *pixels = nullptr;
    NativeHandles::GdiObject bitmap(
        CreateDIBSection(desktop, &info, DIB_RGB_COLORS, &pixels, nullptr, 0));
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
            for (auto &monitor : monitors) {
                RECT intersect;
                if (IntersectRect(&intersect, &strip, &monitor.rect))
                    if (!BitBlt(memory, intersect.left - bounds.left, intersect.top - strip.top,
                                intersect.right - intersect.left, intersect.bottom - intersect.top,
                                desktop, intersect.left, intersect.top, SRCCOPY | CAPTUREBLT)) {
                        ok = false;
                        break;
                    }
            }
            GdiFlush();
            for (int row = 0; ok && row < count; row++)
                ok = writer.Row((unsigned char *)pixels + row * stride, width);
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
static bool SavePng(const std::wstring &stem, const std::vector<Monitor> &monitors, RECT bounds,
                    std::wstring &path) {
    auto temp = stem + L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                std::to_wstring(GetTickCount64()) + L".tmp";
    NativeHandles::Handle file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                           FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file)
        return false;
    bool ok = EncodeDesktop(file, monitors, bounds);
    file.Reset();
    for (unsigned n = 1; ok && n <= 10000; ++n) {
        path = stem + (n == 1 ? L"" : L"_" + std::to_wstring(n)) + L".png";
        if (MoveFileW(temp.c_str(), path.c_str()))
            return true;
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS)
            break;
    }
    auto error = GetLastError();
    DeleteFileW(temp.c_str());
    SetLastError(error);
    return false;
}
static bool Capture(const Preferences &s) {
    ULONGLONG started = GetTickCount64();
    capturePeak = 0;
    if (!DesktopAvailable()) {
        Log(L"SKIP desktop locked or unavailable");
        return false;
    }
    std::vector<Monitor> monitors;
    EnumDisplayMonitors(nullptr, nullptr, MonitorProc, (LPARAM)&monitors);
    if (monitors.empty())
        return false;
    RECT bounds = monitors[0].rect;
    for (auto &m : monitors)
        UnionRect(&bounds, &bounds, &m.rect);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t day[32];
    swprintf_s(day, L"%04u-%02u-%02u", t.wYear, t.wMonth, t.wDay);
    std::wstring dir = s.directory + L"\\" + day, name = FormatName(s.format, t);
    if (name.empty() || !MakeDirectories(dir)) {
        lastError = L"目录或文件名格式无效";
        Log(L"CAPTURE ERROR " + lastError);
        return false;
    }
    std::wstring path;
    if (!SavePng(dir + L"\\" + name, monitors, bounds, path)) {
        Log(L"CAPTURE ERROR cannot save PNG win32=" + std::to_wstring(GetLastError()));
        return false;
    }
    std::wstring json = L"{\"file\":" + Json(path) + L",\"width\":" +
                        std::to_wstring(bounds.right - bounds.left) + L",\"height\":" +
                        std::to_wstring(bounds.bottom - bounds.top) +
                        L",\"capturePeakPrivateWorkingSetBytes\":" +
                        std::to_wstring(capturePeak.load()) + L",\"monitors\":[";
    for (size_t i = 0; i < monitors.size(); i++) {
        auto &m = monitors[i];
        if (i)
            json += L",";
        json += L"{\"name\":" + Json(m.name) + L",\"primary\":" + (m.primary ? L"true" : L"false") +
                L",\"left\":" + std::to_wstring(m.rect.left) + L",\"top\":" +
                std::to_wstring(m.rect.top) + L",\"width\":" +
                std::to_wstring(m.rect.right - m.rect.left) + L",\"height\":" +
                std::to_wstring(m.rect.bottom - m.rect.top) + L"}";
    }
    PortableIni::Save(AppPaths::Data(root) + L"\\last-capture.json",
                      json + L"],\"durationMs\":" + std::to_wstring(GetTickCount64() - started) +
                          L"}");
    Log(L"SAVED " + path + L" native-streaming monitors=" + std::to_wstring(monitors.size()) +
        L" size=" + std::to_wstring(bounds.right - bounds.left) + L"x" +
        std::to_wstring(bounds.bottom - bounds.top) + L" durationMs=" +
        std::to_wstring(GetTickCount64() - started));
    return true;
}
#ifdef NATIVE_TEST_BUILD
static bool (*testCapture)(const Preferences &) = nullptr;
#endif
static DWORD WINAPI Worker(void *p) {
    // Keep PNG encoding behind foreground work without lowering tray UI priority.
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL))
        Log(L"ERROR SetThreadPriority win32=" + std::to_wstring(GetLastError()));
    Preferences *s = (Preferences *)p;
#ifdef NATIVE_TEST_BUILD
    bool ok = testCapture ? testCapture(*s) : Capture(*s);
#else
    bool ok = Capture(*s);
#endif
    delete s;
    Log(L"WORKER done success=" + std::to_wstring(ok) + L" message=" +
        std::to_wstring(IntegratedDone));
    if (!PostMessageW(mainWindow, IntegratedDone, ok, 0)) {
        Log(L"ERROR completion PostMessage win32=" + std::to_wstring(GetLastError()));
        busy = false;
    }
    return 0;
}
static void QueueCapture() {
    // busy.exchange 防止手动和定时任务重叠；Preferences 副本由 Worker 负责释放。
    if (stopRequested || locked || busy.exchange(true)) {
        Log(L"SKIP stopping=" + std::to_wstring(stopRequested) + L" locked=" +
            std::to_wstring(locked) + L" busy=" + std::to_wstring(busy.load()));
        return;
    }
    Log(L"QUEUED");
    Preferences *s = new Preferences(settings);
    HANDLE thread =
        CreateThread(nullptr, 256 * 1024, Worker, s, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread)
        CloseHandle(thread);
    else {
        DWORD error = GetLastError();
        delete s;
        busy = false;
        completionStatus = L"截图线程启动失败";
        Log(L"ERROR CreateThread win32=" + std::to_wstring(error));
    }
}
#ifdef NATIVE_TEST_BUILD
static void (*testOpenFolder)(const std::wstring &) = nullptr;
#endif
static void OpenFolder() {
    // 首次截图前默认目录可能尚未创建，先确保目标存在，避免 Explorer 打开其他位置。
    if (!MakeDirectories(settings.directory)) {
        Log(L"ERROR cannot open capture directory win32=" + std::to_wstring(GetLastError()));
        MessageBoxW(mainWindow, L"截图目录无法创建，请检查保存位置和目录权限。", L"打开保存目录",
                    MB_ICONERROR);
        return;
    }
#ifdef NATIVE_TEST_BUILD
    if (testOpenFolder) {
        testOpenFolder(settings.directory);
        return;
    }
#endif
    std::wstring command = L"explorer.exe \"" + settings.directory + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                       &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
static bool initialized = false;

void Initialize(HWND owner, const std::wstring &directory, std::wstring text) {
    if (initialized)
        return;
    initialized = true;
    mainWindow = owner;
    stopRequested = false;
    root = directory;
    AppPaths::EnsureData(root);
    if (!PortableIni::Migrate(root, ConvertLegacy, text))
        Log(L"CONFIG migration incomplete; check legacy files and groups.ini");
    Load(text);
    Reschedule();
    Log(L"START integrated capture; fileFormat=" + settings.format + L" output=" +
        settings.directory);
}
UINT CompletionMessage() {
    return IntegratedDone;
}
UINT TimerId() {
    return IntegratedTimer;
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
static bool ValidatePreferences(const Preferences &value, std::wstring &error) {
    error.clear();
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (!ValidInterval(value.intervalMinutes))
        error = L"截图间隔请输入 1 到 1440 分钟。";
    else if (value.directory.size() < 3 ||
             !(value.directory[1] == L':' ||
               (value.directory[0] == L'\\' && value.directory[1] == L'\\')) ||
             FormatName(value.format, now).empty())
        error = L"请输入完整保存路径，以及 HH-mm、HH-mm-ss 等文件名格式。";
    return error.empty();
}
bool StagePreferences(const Preferences &value, std::wstring &text, std::wstring &error) {
    if (!ValidatePreferences(value, error))
        return false;
    if (value.directory.find_first_of(L"\r\n") != std::wstring::npos ||
        value.format.find_first_of(L"\r\n") != std::wstring::npos ||
        !MakeDirectories(value.directory)) {
        error = L"截图目录或设置无效。";
        return false;
    }
    text = PortableIni::Replace(text, {L"[capture]"}, CaptureSection(value));
    return true;
}
void ApplyPreferences(const Preferences &value) {
    settings = value;
    Reschedule();
}
// Windows 计时器会重复触发，每次按当地时间重新计算下一个边界，避免累积漂移。
static UINT DelayUntil(ULONGLONG now, ULONGLONG target) {
    return target > now ? (UINT)((target - now + 9999) / 10000) : USER_TIMER_MINIMUM;
}
static void ArmTimer(ULONGLONG now) {
    if (!mainWindow)
        return;
    KillTimer(mainWindow, IntegratedTimer);
    if (!stopRequested && !locked && !paused &&
        !SetTimer(mainWindow, IntegratedTimer, DelayUntil(now, nextTime), nullptr))
        Log(L"ERROR SetTimer win32=" + std::to_wstring(GetLastError()));
}
void Reschedule() {
    auto now = Now();
    nextTime = Next(now);
    ArmTimer(now);
}
void ReloadPreferences(const std::wstring &text) {
    if (initialized) {
        Load(text);
        Reschedule();
    }
}
static void CheckDeadline(ULONGLONG now) {
    // 已排队的旧 WM_TIMER 可能晚于暂停、改配置或锁屏消息抵达。
    if (stopRequested || paused || locked)
        return;
    bool due = now >= nextTime && now - nextTime <= 100000000ULL;
    nextTime = Next(now);
    ArmTimer(now);
    if (due)
        QueueCapture();
}
void OnTimer() {
    CheckDeadline(Now());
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
    Log(L"COMPLETE received success=" + std::to_wstring(success) +
        L" sampledPrivateWorkingSetPeak=" + std::to_wstring(capturePeak.load()));
}
void PrepareStop() {
    stopRequested = true;
    KillTimer(mainWindow, IntegratedTimer);
}
std::wstring StatusText(bool compact) {
    if (!initialized)
        return L"定时截图尚未初始化";
    SYSTEMTIME t = FromTicks(nextTime);
    wchar_t stamp[30];
    swprintf_s(stamp, L"%02u:%02u", t.wHour, t.wMinute);
    std::wstring state = busy     ? L"正在截图…"
                         : paused ? L"定时截图已暂停"
                         : locked ? L"锁屏暂停截图"
                                  : L"下次截图 " + std::wstring(stamp);
    if (compact)
        return state + L"\r\n" +
               (completionStatus.find(L"失败") != std::wstring::npos ? L"截图失败"
                                                                     : completionStatus);
    return state + L" · " + completionStatus;
}
void AddMenu(HMENU parent) {
    HMENU submenu = CreatePopupMenu();
    SYSTEMTIME t = FromTicks(nextTime);
    wchar_t status[80];
    swprintf_s(status, L"下次截图：%02u:%02u（每 %u 分钟）", t.wHour, t.wMinute,
               settings.intervalMinutes);
    AppendMenuW(submenu, MF_STRING | MF_DISABLED, 0,
                paused   ? L"定时截图已暂停"
                : locked ? L"锁屏暂停截图"
                         : status);
    AppendMenuW(submenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(submenu, MF_STRING, CaptureNowCommand, L"立即截图");
    AppendMenuW(submenu, MF_STRING | (paused ? MF_CHECKED : 0), PauseCommand, L"暂停定时截图");
    AppendMenuW(submenu, MF_STRING, SettingsCommand, L"设置保存目录和文件名…");
    AppendMenuW(submenu, MF_STRING, ResourcesCommand, L"截图资源占用");
    AppendMenuW(submenu, MF_STRING, FolderCommand, L"打开截图目录");
    AppendMenuW(parent, MF_POPUP, (UINT_PTR)submenu, L"定时截图");
}
bool HandleMenu(UINT command) {
    if (command >= CaptureNowCommand && command <= FolderCommand)
        Log(L"COMMAND id=" + std::to_wstring(command));
    if (command == CaptureNowCommand)
        QueueCapture();
    else if (command == PauseCommand) {
        paused = !paused;
        Reschedule();
    } else if (command == FolderCommand)
        OpenFolder();
    else
        return false;
    return true;
}
void Shutdown() {
    KillTimer(mainWindow, IntegratedTimer);
    initialized = false;
}

} // namespace CaptureTimer
