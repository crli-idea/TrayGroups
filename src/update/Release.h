#pragma once
#include "../common/NativeHandles.h"
#include "../common/TraySupport.h"
#include <array>
#include <bcrypt.h>
#include <charconv>
#include <vector>
#include <winhttp.h>
namespace Update {
using Bytes   = std::vector<unsigned char>;
using Version = std::array<unsigned, 3>;
struct Release {
    Version     version{};
    std::string tag, hash;
};
// 清单只提供版本、校验值，不接受可执行路径或下载地址。
inline bool ParseVersion(const std::string& text, Version& out) {
    const char* next = text.data();
    const char* end  = next + text.size();
    for (size_t i = 0; i < out.size(); ++i) {
        if (i && (next == end || *next++ != '.'))
            return false;
        auto [after, error] = std::from_chars(next, end, out[i]);
        if (error != std::errc{} || out[i] > 65535 || (after - next > 1 && *next == '0'))
            return false;
        next = after;
    }
    return next == end;
}
inline bool ParseManifest(const Bytes& bytes, Release& release) {
    std::string line(bytes.begin(), bytes.end());
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
        line.pop_back();
    auto space = line.find(' ');
    if (space == std::string::npos || !space || line[0] != 'v')
        return false;
    release.tag  = line.substr(0, space);
    release.hash = line.substr(space + 1);
    return ParseVersion(release.tag.substr(1), release.version) && release.hash.size() == 64 &&
           release.hash.find_first_not_of("0123456789abcdef") == std::string::npos;
}
inline std::string Sha256(const Bytes& bytes) {
    BCRYPT_ALG_HANDLE provider{};
    if (BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return {};
    UCHAR digest[32];
    auto  result = BCryptHash(provider, nullptr, 0, const_cast<PUCHAR>(bytes.data()), (ULONG)bytes.size(), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(provider, 0);
    if (result < 0)
        return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string    hash;
    for (auto value : digest) {
        hash += hex[value >> 4];
        hash += hex[value & 15];
    }
    return hash;
}
using Internet                    = NativeHandles::Unique<HINTERNET, WinHttpCloseHandle>;
inline constexpr wchar_t Latest[] = L"/crli-idea/TrayGroups/releases/latest/download/TrayGroups-update.txt";
inline std::wstring      Asset(const Release& release) {
    return L"/crli-idea/TrayGroups/releases/download/" + TraySupport::Wide(release.tag) + L"/TrayGroups.exe";
}
inline bool Fetch(const std::wstring& path, size_t limit, Bytes& bytes, std::wstring& error) {
    Internet session{WinHttpOpen(L"TrayGroups Update", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
    if (!session || !WinHttpSetTimeouts(session, 6000, 10000, 12000, 20000))
        return false;
    Internet connection{WinHttpConnect(session, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection)
        return false;
    Internet request{WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)};
    DWORD    policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (!request || !WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) ||
        !WinHttpSendRequest(request, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request, nullptr))
        return false;
    DWORD code = 0, length = sizeof(code);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &length, nullptr))
        return false;
    if (code != 200)
        return TraySupport::Fail(error, L"GitHub 返回 HTTP " + std::to_wstring(code) + L"，请稍后重试。");
    bytes.clear();
    unsigned char block[32768];
    DWORD         count = 0;
    while (WinHttpReadData(request, block, sizeof(block), &count)) {
        if (!count)
            return !bytes.empty();
        if (bytes.size() + count > limit)
            return TraySupport::Fail(error, L"下载的文件超过预期大小。");
        bytes.insert(bytes.end(), block, block + count);
    }
    return false;
}
} // namespace Update
