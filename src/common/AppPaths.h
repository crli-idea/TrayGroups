#pragma once
#include <windows.h>

#include <string>
namespace AppPaths {
inline std::wstring Data(const std::wstring& root) {
    return root + L"\\data";
}
inline bool EnsureData(const std::wstring& root) {
    auto dir = Data(root);
    if (CreateDirectoryW(dir.c_str(), nullptr))
        return true;
    auto attributes = GetFileAttributesW(dir.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}
} // namespace AppPaths
