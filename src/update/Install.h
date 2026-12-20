#pragma once
#include "Release.h"
#include "UpdateProtocol.h"

namespace Update {
using NativeHandles::Handle;
inline bool MatchesVersion(const std::wstring &file, const Version &expected) {
    DWORD ignored = 0;
    DWORD size = GetFileVersionInfoSizeW(file.c_str(), &ignored);
    if (!size || size > 1024 * 1024)
        return false;
    Bytes info(size);
    VS_FIXEDFILEINFO *version = nullptr;
    UINT count = 0;
    if (!GetFileVersionInfoW(file.c_str(), 0, size, info.data()) ||
        !VerQueryValueW(info.data(), L"\\", (void **)&version, &count) || count < sizeof(*version))
        return false;
    return version->dwSignature == VS_FFI_SIGNATURE && version->dwFileType == VFT_APP &&
           version->dwFileVersionMS == MAKELONG(expected[1], expected[0]) &&
           version->dwFileVersionLS == MAKELONG(0, expected[2]);
}
inline bool Stage(const std::wstring &path, const Bytes &bytes, const Release &release) {
    if (bytes.empty() || Sha256(bytes) != release.hash)
        return false;
    Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file)
        return false;
    DWORD written = 0;
    bool saved = WriteFile(file, bytes.data(), (DWORD)bytes.size(), &written, nullptr) &&
                 written == bytes.size() && FlushFileBuffers(file);
    file.Reset();
    if (saved && MatchesVersion(path, release.version))
        return true;
    DeleteFileW(path.c_str());
    return false;
}
inline bool Launch(const std::wstring &file) {
    std::wstring command = L"\"" + file + L"\" --background";
    auto directory = file.substr(0, file.find_last_of(L'\\'));
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(file.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        directory.c_str(), &startup, &info))
        return false;
    Handle process(info.hProcess), thread(info.hThread);
    return WaitForSingleObject(process, 2500) == WAIT_TIMEOUT;
}
// 替换前备份原文件。启动失败时原子还原，绝不解压或写入个人配置。
inline bool Install(const std::wstring &target, const std::wstring &staged,
                    const std::wstring &backup, std::wstring &error,
                    bool (*start)(const std::wstring &) = Launch) {
    if (!MoveFileExW(staged.c_str(), target.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = L"无法替换程序，请检查文件是否被占用。";
        if (!start(target))
            error += L"请手动启动原版本。";
        return false;
    }
    if (start(target))
        return true;
    if (MoveFileExW(backup.c_str(), target.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error =
            start(target) ? L"新版未能启动，已恢复并运行原版本。" : L"已恢复原版本，请手动启动。";
    } else {
        error = L"新版未能启动，请从以下备份恢复程序：\n" + backup;
    }
    return false;
}
inline bool Apply(HWND window, HANDLE parent, const std::wstring &target, const std::wstring &data,
                  const Bytes &bytes, const Release &release, std::wstring &error,
                  bool (*start)(const std::wstring &) = Launch) {
    auto staged = data + L"\\TrayGroups-" + std::to_wstring(GetCurrentProcessId()) + L".new";
    if (!Stage(staged, bytes, release)) {
        error = L"新版程序校验失败或无法写入更新文件，原版本保持运行。";
        return false;
    }
    struct Cleanup {
        const std::wstring &path;
        ~Cleanup() {
            DeleteFileW(path.c_str());
        }
    } cleanup{staged};
    auto folder = data + L"\\backup";
    auto backup = folder + L"\\TrayGroups-previous.exe";
    auto temp = backup + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    if ((!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) ||
        !CopyFileW(target.c_str(), temp.c_str(), TRUE)) {
        error = L"无法备份当前程序。请检查程序目录的写入权限。";
        return false;
    }
    Cleanup clearBackup{temp};
    DWORD_PTR guardPid = 0;
    if (WaitForSingleObject(parent, 0) != WAIT_TIMEOUT ||
        !SendMessageTimeoutW(window, RequestExit, GetCurrentProcessId(), 0,
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 5000, &guardPid) ||
        !guardPid) {
        error = L"未能开始安装。请先应用或取消未保存的设置，确认 TrayGroups 正常运行后再试。";
        return false;
    }
    Handle guard(guardPid == NoGuard ? nullptr
                                     : OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                                   FALSE, (DWORD)guardPid));
    if (WaitForSingleObject(parent, 60000) != WAIT_OBJECT_0 ||
        (guard && WaitForSingleObject(guard, 15000) != WAIT_OBJECT_0)) {
        error = L"等待截图或托盘图标恢复超时，未替换程序。请检查恢复记录后重试。";
        return false;
    }
    // 恢复看护异常退出时交还旧版继续恢复。等待期间重新核对暂存文件，防止内容改变。
    DWORD guardStatus = 0;
    Handle verify(CreateFileW(staged.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    Bytes saved(bytes.size());
    DWORD read = 0;
    if ((guard && (!GetExitCodeProcess(guard, &guardStatus) || guardStatus != 0)) || !verify ||
        GetFileSize(verify, nullptr) != bytes.size() ||
        !ReadFile(verify, saved.data(), (DWORD)saved.size(), &read, nullptr) ||
        read != bytes.size() || saved != bytes) {
        error = L"图标恢复或安装文件复核失败，已取消更新。";
        start(target);
        return false;
    }
    verify.Reset();
    if (!MoveFileExW(temp.c_str(), backup.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = L"无法保存备份，已取消更新。";
        start(target);
        return false;
    }
    return Install(target, staged, backup, error, start);
}
} // namespace Update
