#pragma once
#include "TraySupport.h"

// Only files shipped in the EXE are managed. No directory replacement or wildcard deletion.
namespace Bundle {
inline bool Extract(HMODULE image, UINT id, const std::wstring& path, TraySupport::PendingFile& file) {
    auto resource = FindResourceW(image, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!resource)
        return false;
    auto bytes = LockResource(LoadResource(image, resource));
    auto size  = SizeofResource(image, resource);
    return bytes && size && file.Write(path, bytes, size);
}
} // namespace Bundle
