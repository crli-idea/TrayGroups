#pragma once
#include "../common/Bundle.h"
#include <array>
#include <vector>
namespace Bundle {
inline constexpr const wchar_t* Names[]{L"TrayIcon", L"Groups", L"Capture", L"Resources", L"Wallpaper", L"Sshfs", L"Update"};
inline bool                     VersionInfo(const std::wstring& file, VS_FIXEDFILEINFO& result) {
    DWORD ignored = 0;
    DWORD size    = GetFileVersionInfoSizeW(file.c_str(), &ignored);
    if (!size || size > 1024 * 1024)
        return false;
    std::vector<BYTE> info(size);
    VS_FIXEDFILEINFO* version = nullptr;
    UINT              count   = 0;
    if (!GetFileVersionInfoW(file.c_str(), 0, size, info.data()) || !VerQueryValueW(info.data(), L"\\", (void**)&version, &count) ||
        count < sizeof(*version))
        return false;
    wchar_t* name = nullptr;
    if (!VerQueryValueW(info.data(), L"\\StringFileInfo\\040904b0\\ProductName", (void**)&name, &count) || !name || wcscmp(name, L"TrayGroups"))
        return false;
    result = *version;
    return result.dwSignature == VS_FFI_SIGNATURE && result.dwFileType == VFT_APP;
}

class Transaction {
    struct Entry {
        std::wstring             path, backup;
        TraySupport::PendingFile staged;
        bool                     existed{};
    };
    std::array<Entry, std::size(Names)> entries;
    size_t                              installed{};

  public:
    bool Prepare(HMODULE image, const std::wstring& root, const std::wstring& backup) {
        auto dir = root + L"\\plugins";
        if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
        for (size_t i = 0; i < entries.size(); ++i) {
            auto& entry   = entries[i];
            entry.path    = dir + L"\\" + Names[i] + L".dll";
            entry.backup  = backup + L"\\" + Names[i] + L"-previous.dll";
            auto attr     = GetFileAttributesW(entry.path.c_str());
            entry.existed = attr != INVALID_FILE_ATTRIBUTES;
            if ((!entry.existed && GetLastError() != ERROR_FILE_NOT_FOUND) ||
                (entry.existed && ((attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
                                   !CopyFileW(entry.path.c_str(), entry.backup.c_str(), FALSE))) ||
                !Extract(image, 302 + i, entry.path, entry.staged))
                return false;
        }
        return true;
    }
    bool Commit() {
        for (auto& entry : entries) {
            if (!entry.staged.Commit(entry.path, entry.existed))
                return false;
            ++installed;
        }
        return true;
    }
    bool Restore() {
        bool ok = true;
        while (installed) {
            auto& entry = entries[--installed];
            ok = (entry.existed ? TraySupport::ReplaceFileAtomically(entry.backup, entry.path) : DeleteFileW(entry.path.c_str()) != FALSE) && ok;
        }
        return ok;
    }
};
} // namespace Bundle
