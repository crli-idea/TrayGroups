#pragma once
#include "../common/NativeHandles.h"
#include "../common/TraySupport.h"
#include <array>
#include <bcrypt.h>
#include <winhttp.h>
#include <vector>

namespace Update {
using Bytes = std::vector<unsigned char>;
using Version = std::array<unsigned, 3>;
struct Release {
    Version version{};
    std::string tag, hash;
};
// 清单只提供版本、校验值，不接受可执行路径或下载地址。
inline bool ParseVersion(const std::string &text, Version &out) {
    size_t offset = 0;
    for (unsigned i = 0; i < out.size(); ++i) {
        if (i && (offset == text.size() || text[offset++] != '.'))
            return false;
        size_t start = offset;
        unsigned number = 0;
        while (offset < text.size() && text[offset] >= '0' && text[offset] <= '9') {
            number = number * 10 + text[offset++] - '0';
            if (number > 65535)
                return false;
        }
        if (offset == start || (offset > start + 1 && text[start] == '0'))
            return false;
        out[i] = number;
    }
    return offset == text.size();
}
inline bool ParseManifest(const Bytes &bytes, Release &release) {
    std::string line(bytes.begin(), bytes.end());
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
        line.pop_back();
    auto space = line.find(' ');
    if (space == std::string::npos || !space || line[0] != 'v')
        return false;
    release.tag = line.substr(0, space);
    release.hash = line.substr(space + 1);
    return ParseVersion(release.tag.substr(1), release.version) && release.hash.size() == 64 &&
           release.hash.find_first_not_of("0123456789abcdef") == std::string::npos;
}
inline std::string Sha256(const Bytes &bytes) {
    BCRYPT_ALG_HANDLE provider{};
    if (BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return {};
    UCHAR digest[32];
    auto result = BCryptHash(provider, nullptr, 0, const_cast<PUCHAR>(bytes.data()),
                             (ULONG)bytes.size(), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(provider, 0);
    if (result < 0)
        return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string hash;
    for (auto value : digest) {
        hash += hex[value >> 4];
        hash += hex[value & 15];
    }
    return hash;
}
struct Internet {
    HINTERNET handle;
    ~Internet() {
        if (handle)
            WinHttpCloseHandle(handle);
    }
};
inline constexpr wchar_t Latest[] =
    L"/crli-idea/TrayGroups/releases/latest/download/TrayGroups-update.txt";
inline std::wstring Asset(const Release &release) {
    return L"/crli-idea/TrayGroups/releases/download/" + TraySupport::Wide(release.tag) +
           L"/TrayGroups.exe";
}
inline bool Fetch(const std::wstring &path, size_t limit, Bytes &bytes, std::wstring &error) {
    Internet session{WinHttpOpen(L"TrayGroups Update", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr,
                                 nullptr, 0)};
    if (!session.handle || !WinHttpSetTimeouts(session.handle, 6000, 10000, 12000, 20000))
        return false;
    Internet connection{
        WinHttpConnect(session.handle, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.handle)
        return false;
    Internet request{WinHttpOpenRequest(connection.handle, L"GET", path.c_str(), nullptr, nullptr,
                                        nullptr, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)};
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (!request.handle ||
        !WinHttpSetOption(request.handle, WINHTTP_OPTION_REDIRECT_POLICY, &policy,
                          sizeof(policy)) ||
        !WinHttpSendRequest(request.handle, nullptr, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.handle, nullptr))
        return false;
    DWORD code = 0, length = sizeof(code);
    if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &code, &length, nullptr))
        return false;
    if (code != 200) {
        error = L"GitHub 返回 HTTP " + std::to_wstring(code) + L"，请稍后重试。";
        return false;
    }
    bytes.clear();
    unsigned char block[32768];
    DWORD count = 0;
    while (WinHttpReadData(request.handle, block, sizeof(block), &count)) {
        if (!count)
            return !bytes.empty();
        if (bytes.size() + count > limit) {
            error = L"下载的文件超过预期大小。";
            return false;
        }
        bytes.insert(bytes.end(), block, block + count);
    }
    return false;
}
} // namespace Update
