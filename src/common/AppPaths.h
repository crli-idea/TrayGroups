#pragma once
#include <windows.h>
#include <string>

namespace AppPaths {
inline std::wstring Data(const std::wstring &root) {
    return root + L"\\data";
}
inline bool EnsureData(const std::wstring &root) {
    auto dir = Data(root);
    if (CreateDirectoryW(dir.c_str(), nullptr))
        return true;
    auto attributes = GetFileAttributesW(dir.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}
// 仅持有实例锁的宿主迁移运行数据。重名或占用时保留原件，恢复记录单独合并。
inline std::wstring Prepare(const std::wstring &root) {
    if (!EnsureData(root))
        return root;
    auto dir = Data(root);
    for (auto name : {L"\\last-capture.json", L"\\TrayGroups.debug.log",
                      L"\\TrayGroups.debug.log.1", L"\\backup"})
        MoveFileW((root + name).c_str(), (dir + name).c_str());
    return dir;
}
} // namespace AppPaths
