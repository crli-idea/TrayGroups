#include "../common/Win32.h"
#include "../config/PortableIni.h"
#include "SshfsWatch.h"

constexpr wchar_t Prefix[] = L"\\\\sshfs.k\\";
SshfsTarget       SshfsTarget::Parse(const std::wstring& text) {
    auto        fields = PortableIni::Section(text, L"[sshfs]");
    auto        drive = fields[L"drive"], remote = fields[L"remote"];
    auto        switches = PortableIni::Section(text, L"[plugins]");
    const auto& enabled  = switches.contains(L"sshfs") ? switches.at(L"sshfs") : fields[L"enabled"];
    if (enabled != L"1" || drive.size() != 2 || drive[1] != L':' || !remote.starts_with(Prefix) || remote.size() > 240)
        return {};
    CharUpperBuffW(drive.data(), 1);
    if (drive[0] < L'A' || drive[0] > L'Z')
        return {};
    auto         login = remote.substr(std::size(Prefix) - 1);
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
