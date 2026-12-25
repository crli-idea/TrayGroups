#pragma once
#include "../common/TraySupport.h"
#include <algorithm>
#include <initializer_list>
#include <map>
#include <vector>
// 仅供旧配置导入和独立的图标恢复记录使用。
namespace PortableIni {
using TraySupport::Lower;
using TraySupport::Trim;
using Entries = std::map<std::wstring, std::wstring>;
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
} // namespace PortableIni
