# TrayGroups

当前 redesign 分支使用 PlugHelm 原生常驻子集 v1。四个插件各自编译为 Windows x64 DLL，按授权在共享 Runtime 中运行。

| 目录 | 职责 |
| --- | --- |
| [tray](tray/README.md) | 通知区图标分组、折叠、点击和恢复 |
| [capture](capture/README.md) | 按整分钟定时或手动截图，多屏合成 PNG |
| [wallpaper](wallpaper/README.md) | 按显示器硬件标识设置壁纸和方向，识别屏幕、预览和重新应用 |
| [sshfs](sshfs/README.md) | 已保存的 SSHFS-Win 密钥盘检测与受保护重连 |

四个设置窗口使用 [PlugHelm 公共 UI 库](https://github.com/crli-idea/PlugHelm/tree/dbbbf42a089e4aef6bde3097593fb883d764cdec/libs/ui)。每个 Cargo.toml 独立固定 Git 修订，首次构建由 Cargo 拉取。只需对应插件目录，无需本机检出 PlugHelm。各应用维护 layout.rs 和交互逻辑；构建时 compile_app 在 OUT_DIR 生成资源、窗口与 DPI 适配代码。无需独立 UI DLL 或后台进程。

在交互桌面验证：先关闭其他托盘管理实例，再运行 python -B integration/dpi.py <Core产物目录> <四个DLL和SSHFS助手目录>。可在末尾指定应用目录名。该测试用独立提供方切换默认 DPI，验证临时缩放、跨屏移动与窗口重开。

在管理窗口左侧双击应用即可打开设置。带设置窗口的插件在 actions 中声明 `settings`，名称由各插件自行决定。

平台托盘入口和原生树形管理窗口由 [PlugHelm](https://github.com/crli-idea/PlugHelm) 维护。本仓库按插件划分目录，每项独立构建和测试。运行目录下的 plugins/ 可按 group.yml 嵌套组织。插件包放入各自 app/，用户设置由插件独占并保存在 app/ 同级 config.yml。

## Windows 发行包

本仓库的签名插件 ZIP 包含 app/、release.json 和 release.sig，安装位置由组合决定，不携带授权或个人数据。整套包中的 plugins/TrayGroups 可放入独立的运行目录。

[插件开发与更新规范](AGENTS.md#插件开发与更新)禁止把手工维护平台授权表作为插件接入步骤。当前 PlugHelm v1 仍会拒绝未登记的目标或版本，这是平台尚未解决的限制。

发布由 release/plan.json 定义组合，release/package.py 独立构建。先发布 build-vX.Y.Z 候选，核对后离线签名，使用相同提交的 vX.Y.Z 签名数据标签发布。私钥不进入仓库或构建机。更新器使用应用自带的来源和公钥，验证清单签名及文件摘要。
