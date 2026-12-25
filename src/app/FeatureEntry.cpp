#include "Application.h"
#include "../common/DebugLog.h"

// Project features share the same compiler, object layout and runtime.
// Other extensions use the C interface in common/PluginApi.h.
extern "C" __declspec(dllexport) const Plugin* WINAPI TrayGroupsFeatureV1(DWORD compiler, size_t applicationSize, size_t descriptorSize,
                                                                          void (*log)(const std::wstring&)) {
    if (compiler != __GNUC__ * 100 + __GNUC_MINOR__ || applicationSize != sizeof(Application) || descriptorSize != sizeof(Plugin))
        return nullptr;
    DebugLog::hostWrite = log;
    return &TG_FEATURE;
}
