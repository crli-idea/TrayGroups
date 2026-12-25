#include "../../common/Win32.h"

#include "../Application.h"

const Plugin ResourcesPlugin{
    .id    = PluginId::Resources,
    .key   = L"Resources",
    .title = L"资源占用",
    .menu  = [](const Application&, HMENU menu) { AppendMenuW(menu, MF_STRING, IDC_RESOURCES, L"资源占用"); },
    .command =
        [](Application& app, UINT id) {
            if (id != IDC_RESOURCES)
                return false;
            app.resources.Show(app.tray, app.icon, app.plugins.Has(PluginId::Capture));
            return true;
        },
    .stop =
        [](Application& app) {
            if (app.resources.window)
                DestroyWindow(app.resources.window);
        },
};
