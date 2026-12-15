#pragma once
#include "../tray/TrayPanel.h"

// Windows PowerShell 5 的管道可能使用本地代码页。JSON 用转义保留中文和控制字符。
namespace TrayCli {
inline std::string Quote(const std::wstring &value) {
    std::string out = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (wchar_t c : value) {
        if (c < 32 || c >= 127) {
            out += "\\u";
            for (int shift = 12; shift >= 0; shift -= 4)
                out += hex[(c >> shift) & 15];
        } else {
            if (c == '"' || c == '\\')
                out += '\\';
            out += (char)c;
        }
    }
    return out + '"';
}

inline std::string Report(const std::vector<TrayItem> &icons, const TrayConfig::Settings &config,
                          bool panelOnly) {
    auto model = TrayPanel::Build(icons, config);
    std::string result = "{\"total\":" + std::to_string(icons.size()) +
                         ",\"panelCount\":" + std::to_string(model.count) + ",\"icons\":[";
    bool first = true;
    for (size_t index : TrayPanel::DisplayOrder(model)) {
        const auto &icon = icons[index];
        const auto &row = model.rows[index];
        if (panelOnly && !row.Shown())
            continue;
        if (!first)
            result += ',';
        first = false;
        result += "{\"process\":" + Quote(icon.process) + ",\"id\":" + std::to_string(icon.id) +
                  ",\"name\":" + Quote(TrayPanel::FriendlyIconName(icon)) +
                  ",\"group\":" + Quote(row.group) +
                  ",\"panel\":" + (row.Shown() ? "true" : "false") +
                  ",\"reason\":" + Quote(TrayPanel::Reason(row.status)) + "}";
    }
    return result + "]}\r\n";
}

inline int Output(const std::string &text, DWORD stream = STD_OUTPUT_HANDLE) {
    HANDLE output = GetStdHandle(stream);
    if (!output || output == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS))
            return 1;
        output = GetStdHandle(stream);
    }
    DWORD written = 0;
    return WriteFile(output, text.data(), (DWORD)text.size(), &written, nullptr) &&
                   written == text.size()
               ? 0
               : 1;
}
} // namespace TrayCli
