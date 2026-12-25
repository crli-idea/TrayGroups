#include "PluginApi.h"

namespace {
HWND window;
BOOL WINAPI Start(const TG_HostV1* host) {
    if (host->size < sizeof(TG_HostV1) || host->abi != TG_ABI_V1)
        return FALSE;
    window = host->window;
    return SetPropW(window, L"TrayGroups.PluginFixture", window);
}
void WINAPI Stop() {
    RemovePropW(window, L"TrayGroups.PluginFixture");
}
} // namespace

extern "C" __declspec(dllexport) const TG_PluginV1* WINAPI TrayGroupsPluginV1() {
    static const TG_PluginV1 plugin{sizeof(TG_PluginV1), TG_ABI_V1, Start, Stop, nullptr};
    return &plugin;
}
