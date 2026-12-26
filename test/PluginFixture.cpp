#include "PluginApi.h"

namespace {
HWND window;
void Count(const wchar_t* key) {
    SetPropW(window, key, (HANDLE)((ULONG_PTR)GetPropW(window, key) + 1));
}
void WINAPI Notify(UINT event, WPARAM, LPARAM) {
    if (event == TG_EVENT_RELOAD)
        Count(L"Fixture.Reload");
}
BOOL WINAPI Start(const TG_HostV1* host) {
    if (host->size < sizeof(TG_HostV1) || host->abi != TG_ABI_V1)
        return FALSE;
    window = host->window;
    Count(L"Fixture.Start");
    if (GetPropW(window, L"Fixture.Reject"))
        return FALSE;
    return SetPropW(window, L"TrayGroups.PluginFixture", window);
}
void WINAPI Stop() {
    Count(L"Fixture.Stop");
    RemovePropW(window, L"TrayGroups.PluginFixture");
}
} // namespace

extern "C" __declspec(dllexport) const TG_PluginV1* WINAPI TrayGroupsPluginV1() {
    static const TG_PluginV1 plugin{sizeof(TG_PluginV1), TG_ABI_V1, Start, Stop, Notify};
    return &plugin;
}
