#pragma once
#include "../common/Bundle.h"
#include "../config/PortableIni.h"
#include "../config/Profile.h"
#include "../config/TrayConfig.h"

// Only update.exe links this converter. An existing YAML file always wins.
namespace Migration {
using Config::Node;
using std::wstring;
static void ImportInto(Node& root, const wstring& text) {
    static const std::map<wstring, wstring> names{{L"debuglogging", L"debug_logging"},
                                                  {L"foldoriginalicons", L"fold_original_icons"},
                                                  {L"iconmatch", L"icon_match"},
                                                  {L"iconsize", L"icon_size"},
                                                  {L"shownames", L"show_names"},
                                                  {L"showcapture", L"show_capture"},
                                                  {L"outputdirectory", L"output_directory"},
                                                  {L"filenameformat", L"file_name_format"},
                                                  {L"intervalminutes", L"interval_minutes"}};
    auto&                                   plugins = root[L"plugins"];
    auto&                                   groups  = plugins[L"groups"];
    auto&                                   wall    = plugins[L"wallpaper"];
    std::optional<wstring>                  sshfs;
    size_t                                  order = 0;
    for (PortableIni::Reader row{text}; row.Next();) {
        if (!row.Field() || row.section.empty())
            continue;
        auto  section = row.section.substr(1, row.section.size() - 2);
        auto& k       = row.key;
        auto& v       = row.value;
        if ((section == L"settings" && (k == L"debuglogging" || k == L"foldoriginalicons")) ||
            (section == L"panel" && (k == L"shownames" || k == L"showcapture")) || (section == L"sshfs" && k == L"enabled"))
            v = v == L"1" ? L"true" : L"false";
        auto key = names.contains(k) ? names.at(k) : k;
        if (section == L"plugins") {
            plugins[k].FlagTo(L"enabled", v == L"1");
            if (k == L"sshfs")
                sshfs = v;
        } else if (section == L"settings") {
            if (k != L"iconmatch" || std::ranges::find(TrayConfig::MatchModes, v) != std::end(TrayConfig::MatchModes))
                (k == L"debuglogging" ? root[L"host"] : groups).Set(key, v);
        } else if (section == L"grouporder") {
            auto& list = groups[L"order"];
            if (!order)
                list = {};
            list.sequence = true;
            list.Set(std::to_wstring(order++), v);
        } else if (section == L"panel")
            groups[L"panel"].Set(key, v);
        else if (section == L"programs" || section == L"icons" || section == L"paths")
            groups[section].Set(k, v);
        else if (section == L"window")
            root[L"host"][section].Set(k, v);
        else if (section == L"monitors" || section == L"byresolution")
            wall[section == L"monitors" ? section : L"by_resolution"].Set(k, v);
        else if (section == L"capture" || section == L"wallpaper" || section == L"sshfs")
            plugins[section].Set(key, v);
        else
            root[L"legacy"][section].Set(k, v);
    }
    if (sshfs)
        plugins[L"sshfs"].FlagTo(L"enabled", *sshfs == L"1");
}
inline Node Import(const wstring& ini) {
    Node result;
    ImportInto(result, ini);
    return result;
}
inline bool Prepare(const wstring& root, Config::Transaction& tx, wstring& error) {
    if (!tx.Valid())
        return TraySupport::Fail(error, L"已有 groups.yml 无法读取，已取消升级。");
    if (GetFileAttributesW(Config::Path(root).c_str()) != INVALID_FILE_ATTRIBUTES)
        return true;
    wstring ini;
    if (!TraySupport::ReadText(root + L"\\groups.ini", ini))
        return TraySupport::Fail(error, L"无法读取旧分组配置，已取消升级。");
    if (ini.empty())
        return true;
    tx.root = Import(ini);
    return tx.Prepare(error);
}
// Retire only a flat DLL whose contents exactly match the previous EXE.
inline void ArchiveFlatModules(const wstring& root) {
    auto                                        backup = root + L"\\data\\backup\\";
    NativeHandles::Unique<HMODULE, FreeLibrary> old(
        LoadLibraryExW((backup + L"TrayGroups-previous.exe").c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE));
    if (!old)
        return;
    NativeHandles::Unique<HMODULE, FreeLibrary> current(
        LoadLibraryExW((root + L"\\TrayGroups.exe").c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE));
    if (!current)
        return;
    auto packages = Bundle::Catalog(current);
    for (UINT id = 302; id <= 308; ++id) {
        auto data = Bundle::Bytes(old, id);
        if (data.empty())
            continue;
        for (auto& package : packages) {
            auto                  path = root + L"\\plugins\\" + package.id + L".dll";
            NativeHandles::Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                                   FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (!file || GetFileSize(file, nullptr) != data.size())
                continue;
            std::string disk(data.size(), 0);
            DWORD       read{};
            if (ReadFile(file, disk.data(), DWORD(disk.size()), &read, nullptr) && read == disk.size() && data == disk) {
                MoveFileW(path.c_str(), (backup + package.id + L"-flat.dll").c_str());
                break;
            }
        }
    }
}
} // namespace Migration
