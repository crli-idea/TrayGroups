#pragma once
#ifdef _WIN32
#include <PluginApi.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "Fields.h"
// Test-only ABI. No STL or ownership transfer between MinGW and MSVC.
struct Trial {
    Values values;
    void (*opened)();
    int  action; // 0 interactive, 1 save, 2 cancel
    bool initialized = false, saved = false;

    bool Initial(const char* minutes, const char* path, const char* name) const {
        return !strcmp(minutes, values.interval) && !strcmp(path, values.folder) && !strcmp(name, values.format);
    }
    bool Save(const char* minutes, const char* path, const char* name) {
        if (InvalidField(minutes, path, name))
            return false;
        strcpy(values.interval, minutes);
        strcpy(values.folder, path);
        strcpy(values.format, name);
        return saved = true;
    }
};
using Show = void (*)(Trial*);
#ifndef UI_HOST
#ifdef _WIN32
static BOOL WINAPI Start(const TG_HostV3*,const TG_Option*,UINT);
static void WINAPI Stop();
#ifdef _MSC_VER
#pragma comment(linker, "/EXPORT:TrayGroupsPluginV3")
#else
__declspec(dllexport)
#endif
const TG_PluginV3* WINAPI TrayGroupsPluginV3() {
    static const TG_PluginV3 api{sizeof api, TG_ABI_V3,L"pluginfixture",L"1.0.0", Start, Stop, nullptr};
    return &api;
}
#define START static BOOL WINAPI Start(const TG_HostV3*,const TG_Option*,UINT)
#define STOP static void WINAPI Stop()
#define SHOW extern "C" __declspec(dllexport) void ShowSettings(Trial* t)
#else
// Compile the same view without a desktop host or Win32 types.
#define START extern "C" bool Start()
#define STOP extern "C" void Stop()
#define SHOW extern "C" void ShowSettings(Trial* t)
#endif
#endif
