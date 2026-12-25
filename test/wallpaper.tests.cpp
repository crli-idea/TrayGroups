#ifndef UNICODE
#define UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#include "WallpaperTestSupport.h"
#include "../src/config/Profile.h"
#include "../src/common/TraySupport.h"
#include <algorithm>

#include "TestFiles.h"

static bool pass = true;
static void Check(bool condition, const char *name) {
    printf("%s %s\n", condition ? "PASS" : "FAIL", name);
    pass &= condition;
}
static std::vector<unsigned char> Edid() {
    std::vector<unsigned char> bytes(128);
    const unsigned char header[] = {0, 255, 255, 255, 255, 255, 255, 0};
    std::copy(std::begin(header), std::end(header), bytes.begin());
    unsigned manufacturer = (1 << 10) | (2 << 5) | 3;
    bytes[8] = manufacturer >> 8;
    bytes[9] = manufacturer;
    bytes[10] = 0x34;
    bytes[11] = 0x12;
    bytes[57] = 0xff;
    const char serial[] = "Serial ABC\n";
    std::copy(serial, serial + sizeof(serial) - 1, bytes.begin() + 59);
    bytes[75] = 0xfc;
    const char name[] = "Test Monitor\n";
    std::copy(name, name + sizeof(name) - 1, bytes.begin() + 77);
    unsigned sum = 0;
    for (int n = 0; n < 127; ++n)
        sum += bytes[n];
    bytes[127] = (256 - sum % 256) % 256;
    return bytes;
}
static bool ApplyDraft(std::vector<Wallpaper::Draft::Row> edits, DESKTOP_WALLPAPER_POSITION mode, bool changeMode,
                       std::wstring& error,const std::wstring& directory={},Wallpaper::Save* save=nullptr) {
    Wallpaper::Draft draft{std::move(edits)};
    if (changeMode)
        draft.position=mode;
    return draft.Apply(directory,error,save);
}
int wmain(int argc, wchar_t **argv) {
    if (argc < 2)
        return 2;
    std::wstring directory = argv[1], first = directory + L"\\wallpaper-a.bmp",
                 second = directory + L"\\wallpaper-b.bmp",
                 invalid = directory + L"\\wallpaper-invalid.bmp";
    Check(WallpaperTest::MakeImage(first) && WallpaperTest::MakeImage(second),
          "isolated test images created");
    auto bytes = Edid();
    Wallpaper::Monitor decoded;
    Check(Wallpaper::DecodeEdid(bytes, decoded) && decoded.manufacturer == L"ABC" &&
              decoded.product == L"1234" && decoded.serial == L"Serial ABC" &&
              decoded.name == L"Test Monitor",
          "EDID manufacturer, product, descriptor serial and model are decoded generically");
    bytes[20] ^= 1;
    Check(!Wallpaper::DecodeEdid(bytes, decoded), "corrupt EDID checksum is rejected");
    auto monitor = WallpaperTest::Fixture(first).monitors[0], moved = monitor;
    moved.devicePath = L"new-port";
    std::vector<Wallpaper::Monitor> one{monitor}, two{moved};
    Wallpaper::AssignIdentities(one);
    Wallpaper::AssignIdentities(two);
    Check(one[0].identity == two[0].identity && one[0].portableIdentity,
          "hardware serial identity survives source numbering, position and port changes");
    std::vector<Wallpaper::Monitor> duplicates{monitor, moved};
    Wallpaper::AssignIdentities(duplicates);
    Check(!duplicates[0].portableIdentity && duplicates[0].identity != duplicates[1].identity,
          "duplicate serials fall back to distinct device paths instead of guessing");
    monitor.serial.clear();
    one = {monitor};
    Wallpaper::AssignIdentities(one);
    Check(!one[0].portableIdentity && one[0].identity.find(L"device|") == 0,
          "missing serial uses a clearly scoped connection identity");
    WallpaperTest::Backend backend;
    WallpaperTest::snapshot = WallpaperTest::Fixture(first);
    auto a = WallpaperTest::snapshot.monitors[0], b = WallpaperTest::snapshot.monitors[1];
    std::wstring error;
    Check(ApplyDraft({{a, second}}, DWPOS_FILL, false, error) &&
              WallpaperTest::writes.size() == 1 && WallpaperTest::writes[0].first == a.devicePath &&
              WallpaperTest::snapshot.monitors[1].image == first,
          "single-monitor apply addresses the exact device path and leaves the other monitor "
          "untouched");
    WallpaperTest::Reset();
    WallpaperTest::snapshot = WallpaperTest::Fixture(first);
    WallpaperTest::snapshot.monitors[0].connected = false;
    Check(!ApplyDraft({{a, second}}, DWPOS_FILL, false, error) &&
              WallpaperTest::writes.empty(),
          "unplugged display is rejected before any wallpaper write");
    WallpaperTest::snapshot = WallpaperTest::Fixture(first);
    WallpaperTest::snapshot.monitors[0].identity += L"changed";
    Check(!ApplyDraft({{a, second}}, DWPOS_FILL, false, error) &&
              WallpaperTest::writes.empty(),
          "replacement display on the same port cannot inherit the previous target");
    WallpaperTest::snapshot = WallpaperTest::Fixture(first);
    WallpaperTest::snapshot.monitors[1].rect = WallpaperTest::snapshot.monitors[0].rect;
    Check(!ApplyDraft({{a, second}}, DWPOS_FILL, false, error) &&
              WallpaperTest::writes.empty(),
          "cloned displays cannot silently accept independent wallpapers");
    WallpaperTest::snapshot = WallpaperTest::Fixture(first);
    Check(!ApplyDraft({{a, second}, {a, first}}, DWPOS_FILL, false, error) &&
              WallpaperTest::writes.empty(),
          "duplicate targets are rejected before writes");
    Check(!ApplyDraft({{a, L"relative.bmp"}}, DWPOS_FILL, false, error) &&
              WallpaperTest::writes.empty(),
          "relative or missing images cannot be applied");
    FILE *file = _wfopen(invalid.c_str(), L"wb");
    if (file) {
        fputs("not an image", file);
        fclose(file);
    }
    Check(!ApplyDraft({{a, invalid}}, DWPOS_FILL, false, error) &&
              WallpaperTest::writes.empty(),
          "invalid bitmap content is rejected by image decoding");
    WallpaperTest::Reset();
    WallpaperTest::rejectWrite = 2;
    Check(!ApplyDraft({{a, second}, {b, second}}, DWPOS_FIT, true, error) &&
              WallpaperTest::snapshot.monitors[0].image == first &&
              WallpaperTest::snapshot.monitors[1].image == first &&
              WallpaperTest::snapshot.position == DWPOS_FILL &&
              WallpaperTest::positions.size() == 2,
          "failure on second display rolls back first display and global position");
    WallpaperTest::Reset();
    Check(ApplyDraft({}, DWPOS_FILL, false, error) && WallpaperTest::writes.empty() &&
              WallpaperTest::positions.empty(),
          "opening and cancelling without edits performs no system writes");
    std::wstring defaults = directory + L"\\groups.yml";
    TraySupport::WriteText(defaults, L"plugins:\n  capture:\n    interval_minutes: 7\n  groups:\n    icons:\n      fixture: Tools\n  wallpaper:\n    by_resolution:\n      640x480: wallpaper-a.bmp\n");
    auto options = [&]() { Config::Node profile; Config::Read(defaults,profile); return profile.Plugin(L"wallpaper"); };
    auto apply = [&](const Wallpaper::Monitor& monitor, const std::wstring& file, DESKTOP_WALLPAPER_POSITION mode, Config::Transaction& tx) {
        Wallpaper::Save save{tx.root[L"plugins"][L"wallpaper"],[&]{return tx.Prepare(error);},[&]{return tx.Commit(error);}};
        return ApplyDraft({{monitor,file}}, mode, true,error,directory,&save);
    };
    Check(Wallpaper::DefaultImage(directory, 640, 480,options()) == first &&
              Wallpaper::DefaultImage(directory, 800, 600,options()).empty(),
          "default image uses the exact monitor resolution and resolves paths against the portable "
          "root");

    WallpaperTest::Reset();
    WallpaperTest::snapshot = WallpaperTest::Fixture(second);
    WallpaperTest::snapshot.position = DWPOS_SPAN;
    Check(Wallpaper::Reapply(directory, error,options()) && WallpaperTest::reads == 1 &&
              WallpaperTest::writes.size() == 2 &&
              WallpaperTest::snapshot.monitors[0].image == first &&
              WallpaperTest::snapshot.monitors[1].image == first &&
              WallpaperTest::snapshot.monitors[2].image == second &&
              WallpaperTest::snapshot.position == DWPOS_FILL,
          "first menu use reads monitors once and applies resolution defaults in an independent "
          "display mode");

    Config::Transaction firstEdit(defaults);
    Check(apply(a,second,DWPOS_FIT,firstEdit),
          "explicit application saves a portable device selection and position");
    WallpaperTest::Reset();
    WallpaperTest::snapshot = WallpaperTest::Fixture(first);
    WallpaperTest::snapshot.monitors[0].devicePath = L"replacement-port";
    std::swap(WallpaperTest::snapshot.monitors[0], WallpaperTest::snapshot.monitors[1]);
    auto &restored = WallpaperTest::snapshot.monitors[1];
    Check(Wallpaper::Reapply(directory, error,options()) && WallpaperTest::writes.size() == 2 &&
              restored.image == second && WallpaperTest::snapshot.monitors[0].image == first &&
              WallpaperTest::snapshot.position == DWPOS_FIT,
          "reapply restores last applied custom wallpaper by identity after Windows changes it and "
          "ports move");

    WallpaperTest::Reset();
    WallpaperTest::rejectWrite = 1;
    Config::Transaction failedEdit(defaults);
    Check(!apply(restored,first,DWPOS_CENTER,failedEdit),
          "a failed Windows write does not commit a new saved selection");
    WallpaperTest::Reset();
    restored.image = first;
    Check(Wallpaper::Reapply(directory, error,options()) && restored.image == second &&
              WallpaperTest::snapshot.position == DWPOS_FIT,
          "reapply keeps using the previous successful profile after a failed apply");

    auto saved = TraySupport::ReadText(defaults);
    Check(saved.find(L"fixture: Tools") != std::wstring::npos &&
              saved.find(L"interval_minutes: 7") != std::wstring::npos &&
              saved.find(L"wallpaper:") != std::wstring::npos,
          "applying wallpaper keeps grouping and screenshot settings in the same YAML");
    {
        // 文件允许读取但禁止替换。验证 Windows 写入成功、YAML 提交失败的路径。
        NativeHandles::Handle lock(CreateFileW(defaults.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                               nullptr, OPEN_EXISTING, 0, nullptr));
        Config::Transaction update(defaults);
        update.root[L"plugins"][L"groups"][L"icons"].Set(L"fixture",L"Edited");
        update.root[L"plugins"][L"capture"].Set(L"interval_minutes",L"25");
        WallpaperTest::Reset();
        Check(lock && !apply(restored,first,DWPOS_CENTER,update) &&
              WallpaperTest::writes.size() == 2 && restored.image == second &&
              WallpaperTest::snapshot.position == DWPOS_FIT && TraySupport::ReadText(defaults) == saved,
              "blocked file replacement rolls back Windows and preserves all three settings pages");
    }
    {
        Config::Transaction update(defaults);
        update.root[L"plugins"][L"groups"][L"icons"].Set(L"fixture",L"Edited");
        update.root[L"plugins"][L"capture"].Set(L"interval_minutes",L"25");
        WallpaperTest::Reset();
        Check(apply(restored,first,DWPOS_CENTER,update) &&
              TraySupport::ReadText(defaults).find(L"fixture: 'Edited'") != std::wstring::npos &&
              TraySupport::ReadText(defaults).find(L"interval_minutes: 25") != std::wstring::npos && restored.image == first,
              "one commit saves both drafts with the wallpaper selection");
    }
    {
        Config::Transaction stale(defaults);
        stale.root.Set(L"other",L"stale");
        Check(TraySupport::WriteText(defaults, saved) && !stale.Save(error) && TraySupport::ReadText(defaults) == saved,
              "an edit made during a transaction survives a stale commit");
    }
    DeleteFileW(defaults.c_str());
    DeleteFileW(first.c_str());
    DeleteFileW(second.c_str());
    DeleteFileW(invalid.c_str());
    return pass ? 0 : 1;
}
