#pragma once
#include "../common/TraySupport.h"
#include <algorithm>
#include <initializer_list>
#include <map>

// 各模块只替换自己负责的节，避免应用设置、移动窗口或保存壁纸时覆盖其他选项。
namespace PortableIni {
using TraySupport::Lower;
using TraySupport::Trim;
using Entries = std::map<std::wstring, std::wstring>;
inline std::wstring Path(const std::wstring &directory) {
    return directory + L"\\groups.ini";
}
inline bool Read(const std::wstring &file, std::wstring &text) {
    text = TraySupport::ReadText(file);
    if (!text.empty())
        return true;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info))
        return !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !info.nFileSizeHigh &&
               !info.nFileSizeLow;
    return GetLastError() == ERROR_FILE_NOT_FOUND;
}
inline bool Save(const std::wstring &file, const std::wstring &text) {
    auto tmp = file + L".tmp";
    if (TraySupport::Utf8(text).size() > 1024 * 1024 || !TraySupport::WriteText(tmp, text))
        return false;
    return MoveFileExW(tmp.c_str(), file.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
template <class Visit> inline void Lines(const std::wstring &text, Visit visit) {
    std::wstring section;
    for (size_t start = !text.empty() && text.front() == 0xfeff ? 1 : 0; start < text.size();) {
        auto end = text.find(L'\n', start);
        size_t next = end == std::wstring::npos ? text.size() : end + 1;
        auto line = Trim(text.substr(start, next - start));
        bool header = line.size() >= 2 && line.front() == L'[' && line.back() == L']';
        if (header)
            section = Lower(line);
        visit(section, line, header, start, next - start);
        start = next;
    }
}
inline Entries Section(const std::wstring &text, const std::wstring &name) {
    Entries entries;
    Lines(text, [&](const auto &section, const auto &line, bool header, size_t, size_t) {
        if (header || section != name || line.empty() || line.front() == L';' ||
            line.front() == L'#')
            return;
        size_t eq = line.find(L'=');
        if (eq != std::wstring::npos)
            entries[Lower(Trim(line.substr(0, eq)))] = Trim(line.substr(eq + 1));
    });
    return entries;
}
inline std::wstring Without(const std::wstring &text, std::initializer_list<const wchar_t *> names,
                            bool keepPreamble = false) {
    std::wstring kept;
    Lines(text, [&](const auto &section, const auto &, bool, size_t start, size_t count) {
        if ((keepPreamble || !section.empty()) &&
            std::find(names.begin(), names.end(), section) == names.end())
            kept.append(text, start, count);
    });
    return kept;
}
inline std::wstring Replace(const std::wstring &text, std::initializer_list<const wchar_t *> names,
                            const std::wstring &replacement) {
    auto result = Without(text, names, true);
    auto last = result.find_last_not_of(L" \t\r\n");
    if (last == std::wstring::npos)
        return replacement;
    result.resize(last + 1);
    return result + L"\n\n" + replacement;
}
} // namespace PortableIni
