#include "../common/Win32.h"

#include "../common/DebugLog.h"
#include "FeatureApi.h"

extern const Plugin TG_FEATURE;
// Internal plugins share the FeatureHost contract, never the Application layout.
// Other extensions use the C interface in common/PluginApi.h.
#ifdef TG_GROUPS
#define TG_ENTRY TrayGroupsFeatureV4
#else
#define TG_ENTRY TrayGroupsFeatureV3
#endif
extern "C" __declspec(dllexport)
const Plugin* WINAPI TG_ENTRY(DWORD compiler, size_t hostSize, size_t descriptorSize, void (*log)(const std::wstring&)) {
    if (compiler != __GNUC__ * 100 + __GNUC_MINOR__ || hostSize != sizeof(FeatureHost) || descriptorSize != sizeof(Plugin))
        return nullptr;
    DebugLog::hostWrite = log;
    return &TG_FEATURE;
}
