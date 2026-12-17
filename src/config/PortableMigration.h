#pragma once
#include "PortableIni.h"
#include "../common/AppPaths.h"
#include <vector>

namespace PortableIni {
// 只有宿主正常启动时才迁移。命令行查询、看护进程以及设置重载都不触碰旧文件。
inline bool Migrate(const std::wstring &directory,
                    std::wstring (*captureSection)(const std::wstring &), std::wstring &original) {
    auto file = Path(directory);
    std::wstring merged = original;
    std::vector<std::wstring> archive;
    auto append = [&](const std::wstring &part) {
        if (!merged.empty())
            merged += L"\n\n";
        merged += part;
    };
    auto capture = directory + L"\\config.json";
    if (Section(original, L"[capture]").empty()) {
        bool nested = GetFileAttributesW(capture.c_str()) == INVALID_FILE_ATTRIBUTES;
        if (nested)
            capture = directory + L"\\ScreenCaptureTimer\\config.json";
        std::wstring json;
        if (GetFileAttributesW(capture.c_str()) != INVALID_FILE_ATTRIBUTES && !Read(capture, json))
            return false;
        auto part = captureSection(json);
        if (part.empty())
            return false;
        append(part);
        if (!json.empty() && !nested)
            archive.push_back(L"config.json");
    }
    auto defaults = directory + L"\\wallpapers.ini";
    auto profile = directory + L"\\wallpaper-selection.ini";
    std::wstring text;
    if (Section(original, L"[byresolution]").empty() &&
        GetFileAttributesW(defaults.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!Read(defaults, text) || Section(text, L"[byresolution]").empty())
            return false;
        std::wstring body = L"[ByResolution]\n";
        for (const auto &[key, value] : Section(text, L"[byresolution]"))
            body += key + L"=" + value + L"\n";
        append(body);
        archive.push_back(L"wallpapers.ini");
    }
    if (Section(original, L"[wallpaper]").empty() && Section(original, L"[monitors]").empty() &&
        GetFileAttributesW(profile.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!Read(profile, text))
            return false;
        auto position = Section(text, L"[settings]")[L"position"];
        auto images = Section(text, L"[monitors]");
        if (position.empty() && images.empty())
            return false;
        std::wstring body = L"[Wallpaper]\nPosition=" + position + L"\n\n[Monitors]\n";
        for (const auto &[key, value] : images)
            body += key + L"=" + value + L"\n";
        append(body);
        archive.push_back(L"wallpaper-selection.ini");
    }
    if (merged == original)
        return true;
    std::wstring backup;
    if (!archive.empty()) {
        if (!AppPaths::EnsureData(directory))
            return false;
        backup = AppPaths::Data(directory) + L"\\backup";
        if (!CreateDirectoryW(backup.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
        backup += L"\\pre-1.10-" + std::to_wstring(GetTickCount64());
        if (!CreateDirectoryW(backup.c_str(), nullptr) ||
            (!original.empty() &&
             !CopyFileW(file.c_str(), (backup + L"\\groups.ini").c_str(), TRUE)))
            return false;
    }
    std::wstring current;
    if (!Read(file, current) || current != original || !Save(file, merged) ||
        TraySupport::ReadText(file) != merged)
        return false;
    original = std::move(merged);
    for (const auto &name : archive)
        if (!MoveFileW((directory + L"\\" + name).c_str(), (backup + L"\\" + name).c_str()))
            return false;
    return true;
}
} // namespace PortableIni
