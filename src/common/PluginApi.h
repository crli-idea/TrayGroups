#pragma once
#include <windows.h>

// DLL ABI v1. All calls run on the host UI thread. Copy the host struct at
// start. Handles and strings are borrowed through stop. Never throw across ABI.
#define TG_ABI_V1 1u
#define TG_EVENT_TRAY 1u
#define TG_EVENT_SHELL_RESTART 2u
#define TG_EVENT_REFRESH 3u
#define TG_EVENT_RELOAD 4u // Explicit settings reload; not a timer or a DLL upgrade.
#define TG_ACTION_PANEL 1u
#define TG_ACTION_MENU 2u

typedef struct TG_HostV1 {
    DWORD   size;
    DWORD   abi;
    HWND    window;
    HICON   icon;
    LPCWSTR version;
    UINT    trayCallback;
    UINT    actionMessage;
    void(WINAPI* log)(LPCWSTR);
} TG_HostV1;

typedef struct TG_PluginV1 {
    DWORD size;
    DWORD abi;
    BOOL(WINAPI* start)(const TG_HostV1*);
    // Release every window, hook, timer and worker before returning.
    void(WINAPI* stop)(void);
    void(WINAPI* notify)(UINT event, WPARAM w, LPARAM l);
} TG_PluginV1;

typedef const TG_PluginV1*(WINAPI* TG_QueryPlugin)(void);
#ifdef __cplusplus
extern "C"
#endif
    const TG_PluginV1* WINAPI TrayGroupsPluginV1(void);
