#include "../src/common/AppVersion.h"
#include "../src/common/PluginApi.h"
#include "TrayIconEvents.h"
#include <strsafe.h>

namespace {
TG_HostV3      host{};
bool           registered = false;
constexpr UINT IconId     = AppEvents::TrayIconId;

void RegisterIcon() {
    if (registered)
        return;
    NOTIFYICONDATAW icon{sizeof(icon), host.window, IconId, NIF_MESSAGE | NIF_ICON | NIF_TIP, host.trayCallback, host.icon};
    StringCchPrintfW(icon.szTip, ARRAYSIZE(icon.szTip), L"TrayGroups %s · 左键打开，右键菜单", host.version);
    bool added    = Shell_NotifyIconW(NIM_ADD, &icon) || Shell_NotifyIconW(NIM_MODIFY, &icon);
    icon.uVersion = NOTIFYICON_VERSION_4;
    registered    = added && Shell_NotifyIconW(NIM_SETVERSION, &icon);
    if (registered) {
        host.log(L"TRAY registered id=1 version4=1");
    } else {
        if (added)
            Shell_NotifyIconW(NIM_DELETE, &icon);
        host.log(L"TRAY registration failed, retrying on refresh");
    }
}

BOOL WINAPI Start(const TG_HostV3* api, const TG_Option*, UINT) {
    if (!api || api->abi != TG_ABI_V3 || api->size < sizeof(TG_HostV3) || !api->window)
        return FALSE;
    host = *api;
    RegisterIcon();
    return TRUE;
}

void WINAPI Stop() {
    if (registered) {
        NOTIFYICONDATAW icon{sizeof(icon), host.window, IconId};
        Shell_NotifyIconW(NIM_DELETE, &icon);
        registered = false;
    }
    host = {};
}

void WINAPI Notify(UINT event, WPARAM, LPARAM l) {
    if (event == TG_EVENT_SHELL_RESTART)
        registered = false;
    if (event == TG_EVENT_REFRESH || event == TG_EVENT_SHELL_RESTART) {
        RegisterIcon();
        return;
    }
    if (event != TG_EVENT_TRAY)
        return;
    auto action = AppEvents::Decode(l);
    if (action != AppEvents::Action::Ignore)
        PostMessageW(host.window, host.actionMessage, static_cast<WPARAM>(action), 0);
}
} // namespace

extern "C" __declspec(dllexport) const TG_PluginV3* WINAPI TrayGroupsPluginV3() {
    static const TG_PluginV3 plugin{sizeof(TG_PluginV3), TG_ABI_V3, L"trayicon", TRAYGROUPS_VERSION_W, Start, Stop, Notify};
    return &plugin;
}
