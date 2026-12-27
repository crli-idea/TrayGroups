#include "PluginApi.h"
#include <stdlib.h>

// The host owns storage and controls. Copy the two values before returning.
static HWND        window;
static int         count, visible;
static void WINAPI reload(const TG_Option* options, UINT size) {
    for (UINT i = 0; i < size; ++i) {
        if (!wcscmp(options[i].key, L"count"))
            count = _wtoi(options[i].value);
        if (!wcscmp(options[i].key, L"visible"))
            visible = !wcscmp(options[i].value, L"true");
    }
}
static BOOL WINAPI start(const TG_HostV3* host, const TG_Option* options, UINT size) {
    if (!host || host->abi != TG_ABI_V3 || host->size < sizeof(*host) || size != 2)
        return FALSE;
    window = host->window;
    reload(options, size);
    return TRUE;
}
static BOOL WINAPI invoke(LPCWSTR command) {
    if (!wcscmp(command, L"crash"))
        ExitProcess(42);
    if (wcscmp(command, L"ping"))
        return FALSE;
    return SetPropW(window, L"TrayGroups.Demo", (HANDLE)(INT_PTR)(visible ? count : 0));
}
static void WINAPI stop(void) {
    RemovePropW(window, L"TrayGroups.Demo");
    window = NULL;
}
__declspec(dllexport) const TG_PluginV3* WINAPI TrayGroupsPluginV3(void) {
    static const TG_PluginV3 api = {sizeof(api), TG_ABI_V3, L"demo", L"1.0.0", start, stop, NULL, reload, invoke, NULL};
    return &api;
}
