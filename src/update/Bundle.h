#pragma once
#include "../common/Bundle.h"
#include <deque>
#include <vector>
namespace Bundle {
inline bool VersionInfo(const std::wstring& file, VS_FIXEDFILEINFO& result) {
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

inline bool Folder(const std::wstring& path) {
    if (CreateDirectoryW(path.c_str(), nullptr))
        return true;
    auto attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) && !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
}

// Keep all backups until the new process has started. Recovery is idempotent:
// an interruption while restoring can be retried from the same journal.
class Transaction {
    struct Entry {
        std::wstring             path, backup;
        TraySupport::PendingFile staged;
        bool                     existed{};
    };
    std::deque<Entry> entries;
    std::wstring      root, folder, journal;
    size_t            installed{};
    Entry&            Add(const std::wstring& id, bool manifest) {
        auto& entry  = entries.emplace_back();
        entry.path   = root + L"\\plugins\\" + id + (manifest ? L"\\plugin.yml" : L"\\" + id + L".dll");
        entry.backup = folder + L"\\" + id + (manifest ? L"-previous.yml" : L"-previous.dll");
        return entry;
    }
    static bool RestoreFile(const std::wstring& backup, const std::wstring& path) {
        TraySupport::PendingFile file;
        return file.Create(path, [&](HANDLE dest) {
            NativeHandles::Handle src(CreateFileW(backup.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
            BYTE                  buf[32768];
            DWORD                 got;
            while (src && ReadFile(src, buf, sizeof buf, &got, nullptr)) {
                if (!got)
                    return FlushFileBuffers(dest) != FALSE;
                if (!TraySupport::WriteAll(dest, buf, got))
                    break;
            }
            return false;
        }) && file.Commit(path);
    }

  public:
    explicit Transaction(const std::wstring& base) : root(base), folder(root + L"\\data\\backup"), journal(folder + L"\\update.pending") {}
    bool Pending() const { return GetFileAttributesW(journal.c_str()) != INVALID_FILE_ATTRIBUTES; }
    bool Prepare(HMODULE image) {
        auto packages = Catalog(image);
        if (packages.empty() || Pending() || !Folder(root + L"\\plugins"))
            return false;
        std::wstring plan;
        for (auto& package : packages) {
            auto& id = package.id;
            if (!Folder(root + L"\\plugins\\" + id))
                return false;
            plan += id + L" ";
            for (bool manifest : {false, true}) {
                auto& entry   = Add(id, manifest);
                auto  attr    = GetFileAttributesW(entry.path.c_str());
                entry.existed = attr != INVALID_FILE_ATTRIBUTES;
                if ((!entry.existed && GetLastError() != ERROR_FILE_NOT_FOUND) ||
                    (entry.existed && ((attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
                                       !CopyFileW(entry.path.c_str(), entry.backup.c_str(), FALSE))) ||
                    !Extract(image, package.resource + manifest, entry.path, entry.staged))
                    return false;
                plan += entry.existed ? L'1' : L'0';
            }
            plan += L"\n";
        }
        TraySupport::PendingFile marker;
        return TraySupport::PrepareText(marker, journal, plan) && marker.Commit(journal, false);
    }
    bool Commit() {
        for (auto& entry : entries) {
            if (!entry.staged.Commit(entry.path, entry.existed))
                return false;
            ++installed;
        }
        return true;
    }
    bool Finish() { return DeleteFileW(journal.c_str()) != FALSE; }
    bool Restore(bool exe) {
        while (installed) {
            auto& entry = entries[--installed];
            if (entry.existed) {
                if (!RestoreFile(entry.backup, entry.path))
                    return false;
            } else if (!DeleteFileW(entry.path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
                return false;
        }
        if (exe && !RestoreFile(folder + L"\\TrayGroups-previous.exe", root + L"\\TrayGroups.exe"))
            return false;
        return Finish();
    }
    bool Recover() {
        std::wstring text;
        if (!TraySupport::ReadText(journal, text))
            return false;
        if (!TraySupport::ReadPairs(text, L' ', [&](const auto& id, const auto& flags) {
                if (!Identifier(id) || flags.size() != 2 || flags.find_first_not_of(L"01") != flags.npos || !Folder(root + L"\\plugins\\" + id))
                    return false;
                for (bool manifest : {false, true})
                    Add(id, manifest).existed = flags[manifest] == L'1';
                return true;
            }))
            return false;
        installed = entries.size();
        return installed && Restore(true);
    }
};
} // namespace Bundle
