#include "../src/app/Plugins.h"

extern const Plugin GroupsPlugin, ResourcesPlugin, CapturePlugin, WallpaperPlugin, SshfsPlugin, UpdatePlugin;

// Native tests link the real feature callbacks to inject fake monitors and the encoder.
Plugins::Plugins() {
    auto path = TraySupport::ExePath();
    Scan(path.substr(0, path.find_last_of(L'\\')));
    for (auto& item : modules) {
        for (auto p : {&GroupsPlugin, &ResourcesPlugin, &CapturePlugin, &WallpaperPlugin, &SshfsPlugin, &UpdatePlugin}) {
            if (item.spec.id != p->id)
                continue;
            item.linked = p;
            if (item.spec.defaultEnabled)
                enabled.items.push_back(item.feature = p);
        }
    }
}
