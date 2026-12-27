#pragma once
#include "Bundle.h"
#include "Release.h"
#include "UpdateProtocol.h"
namespace Update {
using NativeHandles::Handle;
inline bool MatchesVersion(const std::wstring& file, const Version& expected) {
    VS_FIXEDFILEINFO version{};
    return Bundle::VersionInfo(file, version) && version.dwFileVersionMS == DWORD(MAKELONG(expected[1], expected[0])) &&
           version.dwFileVersionLS == DWORD(MAKELONG(0, expected[2]));
}
inline bool Launch(const std::wstring& file) {
    auto process  = TraySupport::LaunchProcess(file, L"--background", file.substr(0, file.find_last_of(L'\\')));
    auto deadline = GetTickCount64() + 20000;
    while (process && WaitForSingleObject(process, 100) == WAIT_TIMEOUT) {
        auto window = FindWindowW(HostClass, nullptr);
        if (window && TraySupport::WindowPid(window) == GetProcessId(process) && GetPropW(window, Ready))
            return WaitForSingleObject(process, 1000) == WAIT_TIMEOUT;
        // Never overwrite the live files of a slow process. The caller keeps
        // the journal until the next standalone run can settle the upgrade.
        if (GetTickCount64() >= deadline) {
            SetLastError(ERROR_TIMEOUT);
            return false;
        }
    }
    SetLastError(ERROR_PROCESS_ABORTED);
    return false;
}
template <class Start = decltype(&Launch)>
inline bool Apply(HWND window, HANDLE parent, const std::wstring& target, const std::wstring& data, const Bytes& bytes, const Release& release,
                  std::wstring& error, Start start = Launch) {
    TraySupport::PendingFile staged;
    if (bytes.empty() || Sha256(bytes) != release.hash || !staged.Write(data + L"\\TrayGroups", bytes.data(), (DWORD)bytes.size()) ||
        !MatchesVersion(staged.Path(), release.version))
        return TraySupport::Fail(error, L"新版程序校验失败或无法写入更新文件，原版本保持运行。");
    Bundle::Transaction bundle(target.substr(0, target.find_last_of(L'\\')));
    if (bundle.Pending())
        return TraySupport::Fail(error, L"上次升级未完成，请退出程序后运行 update.exe 恢复。");
    auto folder = data + L"\\backup";
    auto backup = folder + L"\\TrayGroups-previous.exe";
    auto temp   = backup + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    if ((!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) || !CopyFileW(target.c_str(), temp.c_str(), TRUE))
        return TraySupport::Fail(error, L"无法备份当前程序。请检查程序目录的写入权限。");
    struct Cleanup {
        const std::wstring& path;
        ~Cleanup() { DeleteFileW(path.c_str()); }
    } clearBackup{temp};
    DWORD_PTR guardPid = NoGuard;
    if (parent && (WaitForSingleObject(parent, 0) != WAIT_TIMEOUT ||
                   !SendMessageTimeoutW(window, RequestExit, GetCurrentProcessId(), 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 5000, &guardPid) || !guardPid))
        return TraySupport::Fail(error, L"未能开始安装。请先应用或取消未保存的设置，确认 TrayGroups 正常运行后再试。");
    Handle guard(guardPid == NoGuard ? nullptr : OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)guardPid));
    if ((parent && WaitForSingleObject(parent, 60000) != WAIT_OBJECT_0) || (guard && WaitForSingleObject(guard, 15000) != WAIT_OBJECT_0))
        return TraySupport::Fail(error, L"等待截图或托盘图标恢复超时，未替换程序。请检查恢复记录后重试。");
    // 恢复看护异常退出时交还旧版继续恢复。等待期间重新核对暂存文件，防止内容改变。
    DWORD  guardStatus = 0;
    Handle verify(CreateFileW(staged.Path().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                              nullptr));
    Bytes  saved(bytes.size());
    DWORD  read = 0;
    // 退出后任一步失败，都从仍在原位置的旧程序恢复运行。
    auto restart = [&](std::wstring message) {
        if (parent && !start(target))
            message += L"请手动启动原版本。";
        return TraySupport::Fail(error, message);
    };
    if ((guard && (!GetExitCodeProcess(guard, &guardStatus) || guardStatus)) || !verify || GetFileSize(verify, nullptr) != bytes.size() ||
        !ReadFile(verify, saved.data(), (DWORD)saved.size(), &read, nullptr) || read != bytes.size() || saved != bytes)
        return restart(L"图标恢复或安装文件复核失败，已取消更新。");
    if (!TraySupport::ReplaceFileAtomically(temp, backup))
        return restart(L"无法保存备份，已取消更新。");
    {
        NativeHandles::Unique<HMODULE, FreeLibrary> image(
            LoadLibraryExW(staged.Path().c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE));
        if (!image || !bundle.Prepare(image))
            return restart(L"无法暂存或备份项目插件，已取消更新。");
    }
    if (!bundle.Commit() || !staged.Commit(target)) {
        if (!bundle.Restore(false))
            return TraySupport::Fail(error, L"插件回滚失败，请检查备份：" + folder);
        return restart(L"程序或插件被占用，已撤回更新。");
    }
    verify.Reset();
    SetLastError(ERROR_SUCCESS);
    if (start(target))
        return bundle.Finish() || TraySupport::Fail(error, L"新版已启动，但未能清除更新记录。");
    if (GetLastError() == ERROR_TIMEOUT)
        return TraySupport::Fail(error, L"启动尚未确认。请退出程序后重新运行 update.exe，恢复上次安装。");
    if (!bundle.Restore(true))
        return TraySupport::Fail(error, L"新版未能启动，请从以下备份目录恢复程序：" + folder);
    return restart(L"新版未能启动，已恢复原版本。");
}
} // namespace Update
