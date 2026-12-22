#pragma once
#include "../common/TraySupport.h"
#include "../tray/TrayPanel.h"
// Windows PowerShell 5 的管道可能使用本地代码页。JSON 用转义保留中文和控制字符。
namespace TrayCli {
inline std::string Quote(const std::wstring& value) {
    return TraySupport::Utf8(TraySupport::Json(value, true));
}
inline std::string Report(std::vector<TrayItem> icons, const TrayConfig::Settings& config, bool panelOnly) {
    auto        model  = TrayPanel::Build(std::move(icons), config);
    std::string result = "{\"total\":" + std::to_string(model.icons.size()) + ",\"panelCount\":" + std::to_string(model.count) + ",\"icons\":[";
    bool        first  = true;
    for (size_t index : TrayPanel::DisplayOrder(model)) {
        const auto& icon = model.icons[index];
        const auto& row  = model.rows[index];
        if (panelOnly && !row.Shown())
            continue;
        if (!first)
            result += ',';
        first = false;
        result += "{\"process\":" + Quote(icon.process) + ",\"id\":" + std::to_string(icon.id) +
                  ",\"name\":" + Quote(TrayPanel::FriendlyIconName(icon)) + ",\"group\":" + Quote(row.group) +
                  ",\"panel\":" + (row.Shown() ? "true" : "false") + ",\"reason\":" + Quote(TrayPanel::Reason(row.status)) + "}";
    }
    return result + "]}\r\n";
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
} // namespace TrayCli
