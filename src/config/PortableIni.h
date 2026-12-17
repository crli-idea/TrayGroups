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
// 同目录临时文件在提交后才替换正式文件。壁纸设置失败时析构自动清理草稿。
class PendingFile {
    std::wstring file, temp;

  public:
    explicit PendingFile(const std::wstring &path) : file(path) {}
    PendingFile(const PendingFile &) = delete;
    PendingFile &operator=(const PendingFile &) = delete;
    ~PendingFile() {
        if (!temp.empty())
            DeleteFileW(temp.c_str());
    }
    bool Prepare(const std::wstring &text) {
        auto bytes = TraySupport::Utf8(text);
        if (!temp.empty() || bytes.size() > 1024 * 1024)
            return false;
        auto name = file + L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                    std::to_wstring(GetTickCount64()) + L".tmp";
        NativeHandles::Handle handle(CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr,
                                                 CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!handle)
            return false;
        temp = name;
        DWORD written = 0;
        return WriteFile(handle, bytes.data(), (DWORD)bytes.size(), &written, nullptr) &&
               written == bytes.size() && FlushFileBuffers(handle);
    }
    bool Commit() {
        if (!MoveFileExW(temp.c_str(), file.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return false;
        temp.clear();
        return true;
    }
};
inline bool Save(const std::wstring &file, const std::wstring &text) {
    PendingFile pending(file);
    return pending.Prepare(text) && pending.Commit();
}
class Transaction {
    std::wstring path, original;
    PendingFile pending;
    bool valid;

  public:
    std::wstring text;
    explicit Transaction(const std::wstring &file)
        : path(file), pending(file), valid(Read(path, original)), text(original) {}
    bool Prepare(std::wstring &error) {
        if (!valid)
            error = L"无法读取 groups.ini，未保存设置。";
        else if (text == original || pending.Prepare(text))
            return true;
        else
            error = L"无法写入配置草稿，请检查目录权限和文件大小。";
        return false;
    }
    bool Commit(std::wstring &error) {
        if (text == original)
            return true;
        std::wstring current;
        if (!Read(path, current) || current != original)
            error = L"groups.ini 已被修改，请重新加载后再试。";
        else if (pending.Commit())
            return true;
        else
            error = L"无法替换 groups.ini，请检查文件权限。";
        return false;
    }
    bool Save(std::wstring &error) {
        return Prepare(error) && Commit(error);
    }
};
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
