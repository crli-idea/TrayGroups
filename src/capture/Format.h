#pragma once
#include "../common/Win32.h"
#include <string_view>

namespace CaptureTimer {
// 配置允许相对目录。预演只检查语法，不在磁盘上创建目录。
inline bool ValidDirectory(std::wstring_view path) {
    if (path.starts_with(L"\\\\?\\"))
        path.remove_prefix(4);
    if (path.empty() || path.find_first_of(L"<>\"|?*\r\n") != path.npos)
        return false;
    if (path.find(L':') == path.npos)
        return !path.starts_with(L"\\") || (path.starts_with(L"\\\\") && path.size() > 2);
    return path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) && path[1] == L':' &&
           (path[2] == L'\\' || path[2] == L'/') && path.find(L':', 2) == path.npos;
}
inline std::wstring FormatName(const std::wstring& format, const SYSTEMTIME& t) {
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
inline const wchar_t* InvalidOutput(const std::wstring& directory, const std::wstring& format) {
    if (!ValidDirectory(directory))
        return L"output_directory";
    SYSTEMTIME now;
    GetLocalTime(&now);
    return format.empty() || FormatName(format, now).empty() ? L"file_name_format" : nullptr;
}
} // namespace CaptureTimer
