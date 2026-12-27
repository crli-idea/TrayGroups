#ifndef UNICODE
#define UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#include "../src/update/Install.h"
#include "../src/common/AppVersion.h"
#include <cstdio>

#include "TestFiles.h"

using namespace Update;
using namespace TraySupport;
static bool passed = true, allowExit = false, failStart = false;
static unsigned stops = 0, starts = 0;
static HANDLE stopped;
static void Check(bool ok, const char *label) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", label);
    passed &= ok;
}
static LRESULT CALLBACK Host(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg != RequestExit)
        return DefWindowProcW(h, msg, w, l);
    ++stops;
    if (!allowExit)
        return 0;
    SetEvent(stopped);
    return NoGuard;
}
static bool StartFixture(const std::wstring &path) {
    ++starts;
    return !failStart || ReadText(path) == L"original";
}
int wmain(int argc, wchar_t **argv) {
    if (argc != 3)
        return 2;
    std::wstring root = argv[1], target = root + L"\\TrayGroups.exe", data = root + L"\\data";
    CreateDirectoryW(data.c_str(), nullptr);
    auto ini = root + L"\\groups.yml", capture = root + L"\\Captures.png",
         wallpaper = root + L"\\wallpaper.jpg";
    WriteText(ini, L"plugins:\n  groups:\n    icons:\n      keep: 工具");
    WriteText(capture, L"capture");
    WriteText(wallpaper, L"wallpaper");
    WriteText(target, L"original");
    auto dir=root+L"\\plugins", module=dir+L"\\capture\\capture.dll", custom=dir+L"\\Custom.dll";
    CreateDirectoryW(dir.c_str(),nullptr);
    CreateDirectoryW((dir+L"\\capture").c_str(),nullptr);
    CreateDirectoryW((dir+L"\\trayicon").c_str(),nullptr);
    auto manifest=dir+L"\\capture\\plugin.yml";
    WriteText(manifest,L"old manifest");
    WriteText(module,L"old plugin");
    WriteText(custom,L"third party");
    WriteText(dir+L"\\trayicon\\trayicon.dll",L"old tray");
    Version first{}, second{};
    Check(ParseVersion("1.10.0", first) && ParseVersion("1.9.99", second) && first > second &&
              !(first > first),
          "numeric version ordering and no reinstall of same version");
    for (auto bad : {"", "1.2", "01.2.3", "1.2.3-rc", "1.2.3/other", "1.65536.0", "-1.2.3"})
        Check(!ParseVersion(bad, first), "invalid or prerelease version is rejected");
    Handle file(
        CreateFileW(argv[2], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!file)
        return 3;
    Bytes bytes(GetFileSize(file, nullptr));
    DWORD got = 0;
    if (!ReadFile(file, bytes.data(), (DWORD)bytes.size(), &got, nullptr) || got != bytes.size())
        return 4;
    auto line = std::string("v" TRAYGROUPS_VERSION_TEXT " ") + Sha256(bytes) + "\r\n";
    Release r;
    Check(!ParseManifest(Bytes(line.begin(), line.end() - 4), r) &&
              ParseManifest(Bytes(line.begin(), line.end()), r) &&
              MatchesVersion(argv[2], r.version),
          "manifest and executable agree on version");
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = Host;
    wc.lpszClassName = L"TrayGroups.UpdateTest";
    RegisterClassW(&wc);
    HWND window = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                wc.hInstance, nullptr);
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stopped = event;
    std::wstring error;
    auto apply = [&] {
        ResetEvent(stopped);
        return Apply(window, stopped, target, data, bytes, r, error, StartFixture);
    };
    bytes.back() ^= 1;
    Check(!apply() && stops == 0 && ReadText(target) == L"original",
          "damaged downloads never stop the application");
    bytes.back() ^= 1;
    ++r.version[2];
    Check(!apply() && stops == 0, "mismatched EXE version is rejected before shutdown");
    --r.version[2];
    Check(!apply() && stops == 1 && starts == 0 && ReadText(target) == L"original",
          "host refusal leaves current EXE running");
    allowExit = true;
    {
        Handle locked(CreateFileW(module.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
        Check(locked && !apply() && ReadText(target)==L"original" && ReadText(dir+L"\\trayicon\\trayicon.dll")==L"old tray",
              "locked plugin rolls back preceding DLL replacements");
        starts=0;
    }
    failStart = true;
    Check(!apply() && starts == 2 && ReadText(target) == L"original",
          "failed launch rolls back and restarts the original");
    Check(ReadText(module)==L"old plugin" && ReadText(custom)==L"third party","failed launch restores bundled DLLs only");
    failStart = false;
    {
        NativeHandles::Unique<HMODULE,FreeLibrary> image(LoadLibraryExW(argv[2],nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE));
        Bundle::Transaction interrupted(root);
        Check(image && interrupted.Prepare(image) && interrupted.Commit() && interrupted.Pending() && ReadText(manifest)!=L"old manifest",
              "interrupted update leaves a durable recovery record");
        WriteText(target,L"unconfirmed version");
    }
    Bundle::Transaction retry(root);
    Check(retry.Pending() && retry.Recover() && !retry.Pending() && ReadText(target)==L"original" && ReadText(module)==L"old plugin" &&
          ReadText(manifest)==L"old manifest" && ReadText(custom)==L"third party", "fresh updater restores EXE, manifests and DLLs after interruption");
    Check(apply() && starts == 3 && MatchesVersion(target, r.version) &&
              ReadText(data + L"\\backup\\TrayGroups-previous.exe") == L"original",
          "successful install keeps backup and launches new EXE");
    Check(GetFileAttributesW((dir+L"\\update\\update.dll").c_str())!=INVALID_FILE_ATTRIBUTES && ReadText(module)!=L"old plugin" && ReadText(custom)==L"third party",
          "update installs embedded modules and keeps third-party files");
    Check(ReadText(ini) == L"plugins:\n  groups:\n    icons:\n      keep: 工具" && ReadText(capture) == L"capture" &&
              ReadText(wallpaper) == L"wallpaper",
          "configuration and personal files survive rollback and install");
    DestroyWindow(window);
    return passed ? 0 : 1;
}
