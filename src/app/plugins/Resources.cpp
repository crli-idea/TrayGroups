#include "../../common/Win32.h"

#include "../Application.h"

static constexpr MenuAction commands[]{
    {IDC_RESOURCES, L"资源占用", [](Application& app) { app.resources.Show(app.tray, app.icon); }},
};
const Plugin ResourcesPlugin{
    .id      = PluginId::Resources,
    .key     = L"Resources",
    .menu    = PluginMenu<commands>::Append,
    .command = PluginMenu<commands>::Dispatch,
    .stop =
        [](Application& app) {
            if (app.resources.window)
                DestroyWindow(app.resources.window);
        },
};
