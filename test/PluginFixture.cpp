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
BOOL WINAPI Start(const TG_HostV3* host,const TG_Option*,UINT) {
    if (host->size < sizeof(TG_HostV3) || host->abi != TG_ABI_V3)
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

extern "C" __declspec(dllexport) const TG_PluginV3* WINAPI TrayGroupsPluginV3() {
    static const TG_PluginV3 plugin{sizeof(TG_PluginV3), TG_ABI_V3,L"pluginfixture",L"1.0.0", Start, Stop, Notify};
    return &plugin;
}
