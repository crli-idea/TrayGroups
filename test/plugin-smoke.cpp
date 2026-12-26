// 实际加载一个发布 DLL。宿主只给测试目录和窗口，不链接其他插件，也不改用户配置。
#include "../src/app/FeatureApi.h"
#include "../plugins/Groups/GroupApi.h"
#include "../plugins/Groups/TrayPopup.h"
#include "../src/capture/CaptureTimer.h"
#include "../src/common/PluginApi.h"
#include "../src/common/Win32.h"
#include "../src/ui/WallpaperPage.h"
#include <cassert>
#include <cstdio>
#include <wtsapi32.h>

struct Host final : FeatureHost {
    std::wstring        root;
    HWND                window = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    HWND                Window() const override { return window; }
    HWND                Settings() const override { return nullptr; }
    HWND                Page(int) const override { return nullptr; }
    const std::wstring& Root() const override { return root; }
    bool                Running() const override { return true; }
    bool                PluginBusy() const override { return false; }
    ResourceStats       Stats() const override { return {}; }
    void                ShowSettings(int) override {}
    void                LogError(const std::wstring&) override { assert(false); }
    LRESULT             RequestExit() override { return 0; }
    Config::Node        WallpaperSettings() const override { return {}; }
    void                RefreshStatus() override {}
    ~Host() { DestroyWindow(window); }
};
static INT_PTR CALLBACK Dialog(HWND, UINT, WPARAM, LPARAM) {
    return FALSE;
}
static unsigned Markers() {
    unsigned count = 0;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND window, LPARAM ptr) -> BOOL {
            if (GetPropW(window, L"Crli.TrayGroups.MonitorIdentify")) {
                assert(GetWindowTextLengthW(window) > 4);
                ++*reinterpret_cast<unsigned*>(ptr);
            }
            return TRUE;
        },
        (LPARAM)&count);
    return count;
}
static void WallpaperCheck(Host& host, const WallpaperApi& api) {
    auto page = CreateDialogW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_WALLPAPER), host.Window(), Dialog);
    assert(page);
    Wallpaper::Draft draft;
    api.initialize(page, host.Root(), draft);
    auto count = std::ranges::count_if(draft.rows, [](auto& row) { return row.monitor.connected; });
    assert(count > 0);
    printf("monitors=%d hardware=%d\n", (int)count, (int)std::ranges::count_if(draft.rows, [](auto& r) { return r.monitor.portableIdentity; }));
    for (int i = 0; i < 2; ++i) {
        assert(api.command(page, IDC_WALL_IDENTIFY, {}));
        assert(Markers() == count);
    }
    api.destroy(page);
    assert(!Markers());
    DestroyWindow(page);
}
static void CaptureCheck(Host& host, const Plugin& plugin, bool real) {
    Config::Node node;
    node.Set(L"interval_minutes", L"1440");
    plugin.start(host, node);
    auto api = plugin.capture;
    assert(api->preferences().intervalMinutes == 1440);
    node.Set(L"interval_minutes", L"23");
    plugin.reload(host, node);
    assert(api->preferences().intervalMinutes == 23);
    plugin.message(host, WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK, 0);
    auto click = std::ranges::find(plugin.actions, IDC_CAPTURE_NOW, &MenuAction::id);
    assert(click != plugin.actions.end());
    click->run(host);
    assert(!plugin.busy());
    if (!real)
        return;
    plugin.message(host, WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK, 0);
    click->run(host);
    assert(plugin.busy());
    click->run(host);
    MSG  msg{};
    auto until = GetTickCount64() + 20000;
    while (plugin.busy() && GetTickCount64() < until) {
        if (PeekMessageW(&msg, host.Window(), CaptureTimer::IntegratedDone, CaptureTimer::IntegratedDone, PM_REMOVE)) {
            assert(msg.wParam);
            plugin.message(host, msg.message, msg.wParam, msg.lParam);
        } else
            Sleep(10);
    }
    assert(!plugin.busy() && api->status(false).find(L"已保存") != std::wstring::npos);
    printf("capture peak=%llu\n", (unsigned long long)api->peak());
    assert(api->peak() && api->peak() < 7 * 1024 * 1024);
}
static void GroupsCheck(Host& host, const GroupApi& api) {
    TraySession session{.refine = nullptr};
    TrayItem icon;
    icon.path = L"C:\\fixture\\group.exe";
    icon.process = L"group.exe";
    icon.owner = host.Window();
    icon.id = 42;
    icon.runtime = {GetCurrentProcessId(), 1, icon.owner, 42};
    icon.callback = WM_APP + 1;
    icon.state = TBSTATE_HIDDEN;
    icon.addressKnown = true;
    auto& rules = session.rules;
    rules.config.assignments[L"path|c:\\fixture\\group.exe"] = L"Tools";
    std::vector<TrayItem> sample{icon}, icons;
    std::vector<TrayPanel::Decision> rows;
    auto list = CreateWindowW(WC_LISTVIEWW, L"", WS_CHILD | LVS_REPORT | LVS_SHAREIMAGELISTS, 0, 0, 100, 100, host.Window(), nullptr,
                              GetModuleHandleW(nullptr), nullptr);
    ImageListOwner images(api.populate({session, rules, icons, rows}, list, &sample));
    assert(images && ListView_GetItemCount(list) == 1 && ImageList_GetImageCount(images) == 1);
    DestroyWindow(list);
    assert(icons.size() == 1 && rows.size() == 1 && rows[0].Shown() && rows[0].group == L"Tools");
    session.icons = std::move(icons);
    PanelWindow panel;
    api.open(session, panel, host.Window(), {60,60});
    assert(IsWindow(panel.window) && ListView_GetItemCount(panel.list) == 1);
    panel.Close();
    assert(!panel.window);
}
static void TrayCheck(Host& host, HMODULE dll) {
    auto query = (TG_QueryPlugin)GetProcAddress(dll, "TrayGroupsPluginV1");
    assert(query);
    auto      api = query();
    TG_HostV1 guest{sizeof(TG_HostV1), TG_ABI_V1,    host.Window(),     LoadIconW(nullptr, IDI_APPLICATION),
                    L"test",           TrayCallback, TrayActionMessage, [](LPCWSTR) {}};
    assert(api && api->abi == TG_ABI_V1 && api->start(&guest));
    for (auto event : {NIN_SELECT, WM_CONTEXTMENU}) {
        api->notify(TG_EVENT_TRAY, 0, MAKELPARAM(event, 1));
        MSG msg{};
        assert(PeekMessageW(&msg, host.Window(), TrayActionMessage, TrayActionMessage, PM_REMOVE));
        assert(msg.wParam == (event == NIN_SELECT ? TG_ACTION_PANEL : TG_ACTION_MENU));
    }
    api->stop();
}
int wmain(int argc, wchar_t** argv) {
    assert(argc >= 4);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Host host;
    host.root           = argv[2];
    std::wstring   name = argv[3];
    const wchar_t* names[]{L"Groups", L"Resources", L"Capture", L"Wallpaper", L"Sshfs", L"Update"};
    for (int repeat = 0; repeat < 2; ++repeat) {
        HMODULE dll = LoadLibraryW(argv[1]);
        assert(dll);
        if (name == L"TrayIcon")
            TrayCheck(host, dll);
        else {
            using Query = const Plugin*(WINAPI*)(DWORD, size_t, size_t, void (*)(const std::wstring&));
            auto query  = (Query)GetProcAddress(dll, "TrayGroupsFeatureV5");
            assert(query);
            auto plugin = query(__GNUC__ * 100 + __GNUC_MINOR__, sizeof(FeatureHost), sizeof(Plugin), [](const std::wstring&) {});
            assert(plugin && plugin->id < PluginId::Count && name == names[(int)plugin->id] && !plugin->actions.empty());
            if (name == L"Groups")
                GroupsCheck(host, *plugin->groups);
            if (name == L"Wallpaper")
                WallpaperCheck(host, *plugin->wallpaper);
            if (name == L"Capture")
                CaptureCheck(host, *plugin, argc > 4 && !repeat);
            if (name == L"Sshfs") {
                Config::Node opts;
                opts.FlagTo(L"enabled", true);
                opts.Set(L"drive", L"Q:");
                assert(plugin->validate(opts));
                opts.Set(L"remote", L"\\\\sshfs.k\\fixture@unmapped.invalid");
                assert(!plugin->validate(opts));
                plugin->start(host, opts);
                auto watchLabel = [&] {
                    HMENU menu = CreatePopupMenu();
                    plugin->menu(menu);
                    wchar_t text[128]{};
                    assert(GetMenuStringW(menu, PauseWatchCommand, text, 128, MF_BYCOMMAND));
                    DestroyMenu(menu);
                    return std::wstring(text);
                };
                auto active = watchLabel();
                plugin->actions.front().run(host);
                auto paused = watchLabel();
                assert(active != paused);
                plugin->reload(host, opts);
                assert(watchLabel() == paused);
                puts("PASS unchanged SSHFS settings preserve manual pause on reload");
            }
            if (plugin->prepareStop)
                plugin->prepareStop();
            if (plugin->stop)
                plugin->stop();
            if (name == L"Groups") {
                WNDCLASSW cls{};
                assert(!GetClassInfoW(GetModuleHandleW(nullptr), PopupClass, &cls));
            }
        }
        assert(FreeLibrary(dll));
        assert(!GetModuleHandleW((name + L".dll").c_str()));
    }
    puts("PASS isolated DLL load, exercise, stop, unload and reload");
    return 0;
}
