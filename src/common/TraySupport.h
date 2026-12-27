#pragma once
#include <windows.h>

#include "tg/win32/NativeHandles.h"
#include <cstdint>
#include <string>
#include <string_view>
// 公共 UTF-8、路径及小型文本文件操作。这里只提供工具函数，不保存应用状态。
namespace TraySupport {
inline bool Fail(std::wstring& error, const std::wstring& message) {
    error = message;
    return false;
}
inline std::wstring RelativeTo(const std::wstring& root, const std::wstring& path) {
    auto prefix = root + L"\\";
    return path.size() > prefix.size() && !_wcsnicmp(path.c_str(), prefix.c_str(), prefix.size()) ? path.substr(prefix.size()) : path;
}
inline std::wstring WindowText(HWND window) {
    std::wstring value(GetWindowTextLengthW(window) + 1, L'\0');
    value.resize(GetWindowTextW(window, value.data(), (int)value.size()));
    return value;
}
inline std::wstring ExePath() {
    wchar_t path[32768];
    DWORD   n = GetModuleFileNameW(nullptr, path, 32768);
    return std::wstring(path, n);
}
inline std::wstring Lower(std::wstring s) {
    if (!s.empty())
        CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}
// Internal line records always terminate with LF. Reject truncated input.
template <class Visitor> bool ReadPairs(std::wstring_view text, wchar_t separator, Visitor visit) {
    while (!text.empty()) {
        auto end   = text.find(L'\n');
        auto line  = text.substr(0, end);
        auto split = line.find(separator);
        if (end == text.npos || !split || split == line.npos || !visit(std::wstring(line.substr(0, split)), std::wstring(line.substr(split + 1))))
            return false;
        text.remove_prefix(end + 1);
    }
    return true;
}
inline std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos)
        return L"";
    return s.substr(a, s.find_last_not_of(L" \t\r\n") - a + 1);
}
// CLI 通过本地代码页时只输出 ASCII，截图元数据保留可读的 Unicode 路径。
inline std::wstring Json(const std::wstring& value, bool ascii = false) {
    std::wstring out = L"\"";
    for (wchar_t c : value) {
        if (c < 32 || (ascii && c >= 127)) {
            wchar_t code[7];
            swprintf_s(code, L"\\u%04x", (unsigned)c);
            out += code;
        } else {
            if (c == L'"' || c == L'\\')
                out += L'\\';
            out += c;
        }
    }
    return out + L'"';
}
inline std::string Utf8(const std::wstring& s) {
    int         n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, 0);
    if (n)
        WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n, nullptr, nullptr);
    return r;
}
inline std::wstring Wide(const std::string& s) {
    int          n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring r(n, 0);
    if (n)
        MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n);
    return r;
}
inline bool WriteAll(HANDLE file, const void* data, DWORD size) {
    DWORD written = 0;
    return WriteFile(file, data, size, &written, nullptr) && written == size;
}
inline int Output(const std::string& text, DWORD stream = STD_OUTPUT_HANDLE) {
    HANDLE output = GetStdHandle(stream);
    if (!output || output == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS))
            return 1;
        output = GetStdHandle(stream);
    }
    return TraySupport::WriteAll(output, text.data(), (DWORD)text.size()) ? 0 : 1;
}
inline bool ReplaceFileAtomically(const std::wstring& from, const std::wstring& to) {
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
// 只清理由自己成功创建的临时文件。提交前始终关闭句柄，失败时保留原始错误码。
class PendingFile {
    std::wstring temp;
    bool         ready = false;

  public:
    PendingFile()                                     = default;
    PendingFile(const PendingFile&)                   = delete;
    PendingFile&        operator=(const PendingFile&) = delete;
    const std::wstring& Path() const { return temp; }
    ~PendingFile() {
        if (temp.empty())
            return;
        auto error = GetLastError();
        DeleteFileW(temp.c_str());
        SetLastError(error);
    }
    template <class Writer> bool Create(const std::wstring& target, Writer write) {
        if (!temp.empty())
            return false;
        // 一笔回滚中的事务可能仍持有旧临时文件，不能只用时钟区分同一进程内的提交。
        static volatile LONG  sequence = 0;
        auto                  name     = target + L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L"." +
                                         std::to_wstring(InterlockedIncrement(&sequence)) + L".tmp";
        NativeHandles::Handle file(CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file)
            return false;
        temp  = std::move(name);
        ready = write((HANDLE)file);
        return ready;
    }
    bool Write(const std::wstring& target, const void* bytes, DWORD size) {
        return Create(target, [&](HANDLE file) { return WriteAll(file, bytes, size) && FlushFileBuffers(file); });
    }
    bool Commit(const std::wstring& target, bool replace = true) {
        if (!ready || !(replace ? ReplaceFileAtomically(temp, target) : MoveFileW(temp.c_str(), target.c_str())))
            return false;
        temp.clear();
        ready = false;
        return true;
    }
};
// 统一进程创建和线程句柄释放，调用者只保留需要等待的进程。
inline NativeHandles::Handle LaunchProcess(const std::wstring& file, const std::wstring& args, const std::wstring& directory, bool hidden = false) {
    auto         command = L"\"" + file + L"\" " + args;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    if (hidden)
        startup.dwFlags = STARTF_USESHOWWINDOW;
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(file.c_str(), command.data(), nullptr, nullptr, FALSE, hidden ? CREATE_NO_WINDOW : 0, nullptr, directory.c_str(), &startup,
                        &info))
        return NativeHandles::Handle{};
    CloseHandle(info.hThread);
    return NativeHandles::Handle(info.hProcess);
}
inline DWORD WindowPid(HWND window) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return pid;
}
inline NativeHandles::Handle QueryProcess(DWORD pid) {
    return NativeHandles::Handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
}
inline uint64_t FileTicks(FILETIME t) {
    return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}
inline uint64_t ProcessStart(HANDLE process) {
    FILETIME created, exit, kernel, user;
    if (!process || !GetProcessTimes(process, &created, &exit, &kernel, &user))
        return 0;
    return FileTicks(created);
}
inline std::wstring ProcessPath(HANDLE process) {
    wchar_t path[32768];
    DWORD   size = std::size(path);
    return process && QueryFullProcessImageNameW(process, 0, path, &size) ? std::wstring(path, size) : L"";
}
inline bool ReadText(const std::wstring& path, std::wstring& text) {
    text.clear();
    NativeHandles::Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file)
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart > 1024 * 1024)
        return false;
    std::string bytes(size.LowPart, 0);
    DWORD       got = 0;
    if (!ReadFile(file, bytes.data(), size.LowPart, &got, nullptr) || got != size.LowPart)
        return false;
    if (got && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), got, nullptr, 0))
        return false;
    text = Wide(bytes);
    return !got || !text.empty();
}
inline std::wstring ReadText(const std::wstring& path) {
    std::wstring text;
    ReadText(path, text);
    return text;
}
inline bool PrepareText(PendingFile& pending, const std::wstring& path, const std::wstring& text) {
    auto bytes = TraySupport::Utf8(text);
    return bytes.size() <= 1024 * 1024 && pending.Write(path, bytes.data(), (DWORD)bytes.size());
}
inline bool SaveText(const std::wstring& file, const std::wstring& text) {
    PendingFile pending;
    return PrepareText(pending, file, text) && pending.Commit(file);
}
inline std::wstring Escape(std::wstring s) {
    for (auto& c : s)
        if (c == L'\t' || c == L'\r' || c == L'\n')
            c = L' ';
    return s;
}
inline std::wstring FileName(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return Lower(path.substr(p == std::wstring::npos ? 0 : p + 1));
}
} // namespace TraySupport
