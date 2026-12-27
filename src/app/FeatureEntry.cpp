#include "../common/AppVersion.h"
#include "../common/DebugLog.h"
#include "../common/PluginApi.h"
#include "../common/Win32.h"
#include "FeatureApi.h"

extern const Plugin TG_FEATURE;
// Only bundled UI adapters share a compiler-specific desktop contract.
static const void* WINAPI Native(DWORD compiler, SIZE_T hostSize, SIZE_T descriptorSize, void(WINAPI* log)(LPCWSTR)) {
    if (compiler != __GNUC__ * 100 + __GNUC_MINOR__ || hostSize != sizeof(FeatureHost) || descriptorSize != sizeof(Plugin))
        return nullptr;
    DebugLog::hostWrite = log;
    return &TG_FEATURE;
}
#define TG_NAME_(value) #value
#define TG_NAME(value) TG_NAME_(value)
extern "C" __declspec(dllexport) const TG_PluginV3* WINAPI TrayGroupsPluginV3() {
    static const TG_PluginV3 descriptor{sizeof(TG_PluginV3),
                                        TG_ABI_V3,
                                        TRAYGROUPS_WIDEN(TG_NAME(TG_NAME_ID)),
                                        TRAYGROUPS_VERSION_W,
                                        nullptr,
                                        nullptr,
                                        nullptr,
                                        nullptr,
                                        nullptr,
                                        Native};
    return &descriptor;
}
