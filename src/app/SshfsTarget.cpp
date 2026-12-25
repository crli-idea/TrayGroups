#include "../common/Win32.h"
#include "SshfsWatch.h"

SshfsTarget SshfsTarget::Mapping(std::wstring drive, const std::wstring& remote) {
    if (drive.size() != 2 || drive[1] != L':' || remote.size() > 240)
        return {};
    auto slash  = remote.find(L'\\', 2);
    auto prefix = TraySupport::Lower(remote.substr(0, slash));
    if (slash == remote.npos || (prefix != L"\\\\sshfs.k" && prefix != L"\\\\sshfs.kr"))
        return {};
    CharUpperBuffW(drive.data(), 1);
    if (drive[0] < L'A' || drive[0] > L'Z')
        return {};
    auto         login = remote.substr(slash + 1);
    std::wstring port  = L"22";
    const auto   sep   = login.find(L'!');
    if (sep != login.npos) {
        port = login.substr(sep + 1);
        login.resize(sep);
        if (port.empty() || port.size() > 5 || port.find_first_not_of(L"0123456789") != port.npos || !_wtoi(port.c_str()) ||
            _wtoi(port.c_str()) > 65535)
            return {};
    }
    const auto at = login.find(L'@');
    if (at == login.npos || !at || at + 1 == login.size() || login.front() == L'-' || login[at + 1] == L'-' || login.rfind(L'@') != at ||
        login.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._@-") != login.npos)
        return {};
    return {drive, remote, login, port};
}

SshfsSelection SshfsSelection::Parse(const std::wstring& text) {
    auto  ini     = PortableIni::PluginSections(text);
    auto& options = ini[L"[sshfs]"];
    if (ini[L"[plugins]"].Get(L"sshfs", options.Get(L"enabled")) != L"1")
        return {};
    auto drive = options.Get(L"drive"), remote = options.Get(L"remote");
    return {drive.empty() && remote.empty(), SshfsTarget::Mapping(drive, remote)};
}

std::wstring SshfsSelection::Saved(const std::wstring& drive) {
    auto    key = L"Network\\" + drive.substr(0, 1);
    wchar_t remote[512]{};
    DWORD   size = sizeof(remote);
    return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"RemotePath", RRF_RT_REG_SZ, nullptr, remote, &size) == ERROR_SUCCESS ? remote : L"";
}

SshfsTarget SshfsSelection::Resolve(const std::wstring& drive, const std::wstring& remote) const {
    if (automatic)
        return SshfsTarget::Mapping(drive, remote);
    return drive == fixed.drive && remote == fixed.remote ? fixed : SshfsTarget{};
}
