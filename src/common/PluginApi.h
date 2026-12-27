#pragma once
#include <windows.h>

// Public C ABI. Calls run on the plugin's window thread. Copy the host struct at
// start. Handles and strings are borrowed through stop. Never throw across ABI.
#define TG_ABI_V3 3u
#define TG_EVENT_TRAY 1u
#define TG_EVENT_SHELL_RESTART 2u
#define TG_EVENT_REFRESH 3u
#define TG_EVENT_RELOAD 4u // Explicit settings reload; not a timer or a DLL upgrade.
#define TG_ACTION_PANEL 1u
#define TG_ACTION_MENU 2u

typedef struct TG_Option {
    LPCWSTR key, value;
} TG_Option;
// Values are borrowed only during start/reload. The host owns groups.yml.
typedef struct TG_HostV3 {
    DWORD   size;
    DWORD   abi;
    HWND    window;
    HICON   icon;
    LPCWSTR version;
    UINT    trayCallback;
    UINT    actionMessage;
    void(WINAPI* log)(LPCWSTR);
} TG_HostV3;

typedef struct TG_PluginV3 {
    DWORD   size;
    DWORD   abi;
    LPCWSTR id, version;
    BOOL(WINAPI* start)(const TG_HostV3*, const TG_Option*, UINT);
    // Release every window, hook, timer and worker before returning.
    void(WINAPI* stop)(void);
    void(WINAPI* notify)(UINT event, WPARAM w, LPARAM l);
    void(WINAPI* reload)(const TG_Option*, UINT);
    BOOL(WINAPI* invoke)(LPCWSTR command);
    // Only packaged desktop adapters use this private, version-checked capability.
    const void*(WINAPI* native)(DWORD compiler, SIZE_T hostSize, SIZE_T descriptorSize, void(WINAPI* log)(LPCWSTR));
} TG_PluginV3;

typedef const TG_PluginV3*(WINAPI* TG_QueryPlugin)(void);
#ifdef __cplusplus
extern "C"
#endif
    const TG_PluginV3* WINAPI TrayGroupsPluginV3(void);
