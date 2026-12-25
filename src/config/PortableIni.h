#pragma once
#include "../common/TraySupport.h"
#include <algorithm>
#include <initializer_list>
#include <map>
#include <vector>
// 各模块只替换自己负责的节，避免应用设置、移动窗口或保存壁纸时覆盖其他选项。
namespace PortableIni {
using TraySupport::Lower;
using TraySupport::Trim;
using Entries = std::map<std::wstring, std::wstring>;
inline std::wstring Path(const std::wstring& directory) {
    return directory + L"\\groups.ini";
}
using TraySupport::PendingFile;
inline bool PrepareText(PendingFile& pending, const std::wstring& path, const std::wstring& text) {
    auto bytes = TraySupport::Utf8(text);
    return bytes.size() <= 1024 * 1024 && pending.Write(path, bytes.data(), (DWORD)bytes.size());
}
inline bool Save(const std::wstring& file, const std::wstring& text) {
    PendingFile pending;
    return PrepareText(pending, file, text) && pending.Commit(file);
}
class Transaction {
    std::wstring path, original;
    PendingFile  pending;
    bool         valid;

  public:
    std::wstring text;
    explicit Transaction(const std::wstring& file) : path(file), valid(TraySupport::ReadText(path, original)), text(original) {}
    bool Prepare(std::wstring& error) {
        if (!valid)
            return TraySupport::Fail(error, L"无法读取 groups.ini，未保存设置。");
        return text == original || PrepareText(pending, path, text) || TraySupport::Fail(error, L"无法写入配置草稿，请检查目录权限和文件大小。");
    }
    bool Commit(std::wstring& error) {
        if (text == original)
            return true;
        std::wstring current;
        if (!TraySupport::ReadText(path, current) || current != original)
            return TraySupport::Fail(error, L"groups.ini 已被修改，请重新加载后再试。");
        return pending.Commit(path) || TraySupport::Fail(error, L"无法替换 groups.ini，请检查文件权限。");
    }
    bool Save() {
        std::wstring error;
        return Save(error);
    }
    bool Save(std::wstring& error) { return Prepare(error) && Commit(error); }
};
// 一次解析一行。保留原文偏移，编辑单条规则时不重写缩进、注释或换行。
struct Reader {
    const std::wstring& text;
    size_t              start = 0, next = !text.empty() && text.front() == 0xfeff ? 1 : 0;
    std::wstring        section, line, key, value;
    bool                header = false;
    bool                Next() {
        if (next >= text.size())
            return false;
        start    = next;
        auto end = text.find(L'\n', start);
        next     = end == text.npos ? text.size() : end + 1;
        line     = Trim(text.substr(start, next - start));
        header   = line.size() >= 2 && line.front() == L'[' && line.back() == L']';
        if (header)
            section = Lower(line);
        return true;
    }
    bool Comment() const { return line.empty() || line.front() == L';' || line.front() == L'#'; }
    bool Field() {
        auto eq = line.find(L'=');
        if (header || Comment() || eq == line.npos)
            return false;
        key   = Lower(Trim(line.substr(0, eq)));
        value = Trim(line.substr(eq + 1));
        return true;
    }
};
// 只替换最后生效的键，保留其他节、注释、BOM 和换行。
inline void SetFlag(std::wstring& text, const std::wstring& section, const std::wstring& key, bool on) {
    auto         target = Lower(section);
    std::wstring value  = key + (on ? L"=1" : L"=0");
    auto         name   = Lower(key);
    size_t       header = std::wstring::npos, field = std::wstring::npos, length = 0;
    for (Reader row{text}; row.Next();) {
        if (row.section != target)
            continue;
        if (row.header)
            header = row.next;
        if (row.Field() && row.key == name) {
            field  = text.find(row.line, row.start);
            length = row.line.size();
        }
    }
    std::wstring nl = text.find(L"\r\n") == text.npos ? L"\n" : L"\r\n";
    if (field != text.npos)
        text.replace(field, length, value);
    else if (header != text.npos)
        text.insert(header, (header && text[header - 1] != L'\n' ? nl : L"") + value + nl);
    else
        text += (text.empty() ? L"" : nl) + section + nl + value + nl;
}

// 单次读取多个节。顺序和重复键留给调用方处理，只有明确要求映射时才覆盖旧值。
struct SectionRows {
    std::vector<std::pair<std::wstring, std::wstring>> rows;
    std::wstring Get(const std::wstring& key, const std::wstring& fallback = {}, bool (*accept)(const std::wstring&) = nullptr) const {
        for (auto it = rows.rbegin(); it != rows.rend(); ++it)
            if (it->first == key && (!accept || accept(it->second)))
                return it->second;
        return fallback;
    }
    Entries AsMap() const {
        Entries result;
        for (const auto& [key, value] : rows)
            result[key] = value;
        return result;
    }
};
inline auto Sections(const std::wstring& text, std::initializer_list<const wchar_t*> only = {}) {
    std::map<std::wstring, SectionRows> sections;
    for (Reader row{text}; row.Next();)
        if ((!only.size() || std::find(only.begin(), only.end(), row.section) != only.end()) && row.Field())
            sections[row.section].rows.emplace_back(std::move(row.key), std::move(row.value));
    return sections;
}
inline auto PluginSections(const std::wstring& text) {
    return Sections(text, {L"[plugins]", L"[sshfs]"});
}
inline Entries Section(const std::wstring& text, const std::wstring& name) {
    Entries result;
    for (Reader row{text}; row.Next();)
        if (row.section == name && row.Field())
            result[std::move(row.key)] = std::move(row.value);
    return result;
}
inline std::wstring Serialize(const std::wstring& header, const Entries& fields) {
    std::wstring text = header + L"\n";
    for (const auto& [k, v] : fields)
        text += TraySupport::Escape(k) + L"=" + TraySupport::Escape(v) + L"\n";
    return text;
}
inline std::wstring Without(const std::wstring& text, std::initializer_list<const wchar_t*> names, bool keepPreamble = false) {
    std::wstring kept;
    for (Reader row{text}; row.Next();)
        if ((keepPreamble || !row.section.empty()) && std::find(names.begin(), names.end(), row.section) == names.end())
            kept.append(text, row.start, row.next - row.start);
    return kept;
}
inline std::wstring Replace(const std::wstring& text, std::initializer_list<const wchar_t*> names, const std::wstring& replacement) {
    auto result = Without(text, names, true);
    auto last   = result.find_last_not_of(L" \t\r\n");
    if (last == std::wstring::npos)
        return replacement;
    result.resize(last + 1);
    return result + L"\n\n" + replacement;
}
} // namespace PortableIni
