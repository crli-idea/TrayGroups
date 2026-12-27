#pragma once
#include "TraySupport.h"
#include <algorithm>
#include <vector>

// Only files shipped in the EXE are managed. No directory replacement or wildcard deletion.
namespace Bundle {
inline std::string Bytes(HMODULE image, UINT id) {
    auto r    = FindResourceW(image, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    auto data = r ? static_cast<const char*>(LockResource(LoadResource(image, r))) : nullptr;
    return data ? std::string(data, SizeofResource(image, r)) : std::string{};
}
inline bool Identifier(const std::wstring& s) {
    return !s.empty() && s.size() <= 48 && s[0] >= L'a' && s[0] <= L'z' && s.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789_-") == s.npos;
}
struct Package {
    std::wstring id;
    UINT         resource;
};
inline std::vector<Package> Catalog(HMODULE image) {
    auto                 text = TraySupport::Wide(Bytes(image, 310));
    std::vector<Package> result;
    for (size_t start = 0; start < text.size();) {
        auto end = text.find(L'\n', start);
        auto id  = TraySupport::Trim(text.substr(start, end - start));
        if (!Identifier(id) || result.size() >= 512 || std::ranges::find(result, id, &Package::id) != result.end())
            return {};
        result.push_back({id, 1000u + 2u * UINT(result.size())});
        if (end == text.npos)
            break;
        start = end + 1;
    }
    return result;
}
inline bool Extract(HMODULE image, UINT id, const std::wstring& path, TraySupport::PendingFile& file) {
    auto resource = FindResourceW(image, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!resource)
        return false;
    auto bytes = LockResource(LoadResource(image, resource));
    auto size  = SizeofResource(image, resource);
    return bytes && size && file.Write(path, bytes, size);
}
} // namespace Bundle
