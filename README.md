# TrayGroups

[PlugHelm](https://github.com/crli-idea/PlugHelm) 的 Windows 插件集合。每个插件独立构建、单独运行，可以只装需要的插件。管理器、通用通信库和协议由 PlugHelm 仓库维护。

| 插件 | ID | 功能 |
| --- | --- | --- |
| [插件管理](control/README.md) | `control` | 树形分组、拖动、批量启停、配置表单、更新页 |
| [命令行](cli/README.md) | `cli` | ph、预演、JSON 和独立管理入口 |
| [安装与更新](update/README.md) | `update` | 独立窗口、可信清单、周期检查、安装与回滚 |
| [TrayGroups](tray/README.md) | `tray` | 托盘图标分组、点击转发和退出恢复 |
| [定时截图](capture/README.md) | `capture` | 按本地时间对齐，合并多屏并按日期保存 PNG |
| [显示器壁纸](wallpaper/README.md) | `wallpaper` | 按设备或分辨率匹配图片，预览并应用 |
| [网络盘恢复](sshfs/README.md) | `sshfs` | 检查并恢复当前用户保存的 SSHFS-Win 密钥映射 |

[PlugHelm](collections/plughelm/collection.yml) 和 [TrayGroups](collections/traygroups/collection.yml) 是两个并列的逻辑组。组内可继续嵌套。源码位置与组无关，用户修改存入管理器的配置。只使用协议 v2 和明确授权的本地用户通道。

## 试用管理界面

需要 Rust、链接器、Python 3 和支持 `daemon` 的 PlugHelm。Windows GNU 工具链构建更新器还需 C 编译器和 ar。以下从插件仓库根执行。若本机已有托盘实例，先以示例的四个包试用，避免重复注册 T。

```powershell
$PlugHelm = (Resolve-Path ..\..\target\release\plughelm.exe).Path
foreach ($id in 'cli','control','update','capture') {
    cargo build --release --locked --manifest-path "$id/Cargo.toml"
    if ($LASTEXITCODE) { throw "Build failed: $id" }
}
python bundle.py $PlugHelm target/demo --plugins cli control update capture --accept-defaults
Start-Process .\target\demo\plughelm.exe -ArgumentList daemon -WindowStyle Hidden
.\target\demo\plugins\cli\ph.exe tree
.\target\demo\plugins\control\control.exe
```

退出测试实例：`target\demo\plugins\cli\ph.exe exit --yes`。完整组合还需编译 tray、wallpaper、sshfs，打包时省略 --plugins。bundle.py 只接受空目录；不带 --accept-defaults 时只准备文件，全部保持禁用。显式接受推荐配置后仅启用已选的 control、cli、update、tray 并按脚本列出的范围授权；用户管理客户端有管理权，请只使用可信包。其他插件按需手动启用。CLI 与控制窗口共用 [kit](kit/README.md)，管理器不需要此库。Linux 使用无界面 CLI，构建和打包时选择 cli，使用 --release 指定 Linux 产物目录。

## 源码布局

本仓库可独立检出，或放在 [PlugHelm 的插件开发目录](https://github.com/crli-idea/PlugHelm/tree/main/plugins) 下。每个插件有独立的源码、清单、README 和 `test/`，例如 [tray/test/](tray/test/)。[integration/](integration/check.py) 提供共享测试入口并验证多插件隔离。

## 构建与联调

在 Windows x64 安装 Rust 和对应链接器，从仓库根目录执行。以截图为例：

```powershell
cargo build --release --locked --manifest-path capture/Cargo.toml
cargo test --release --locked --manifest-path capture/Cargo.toml
```

产物在 `target/release/`。首次构建需下载依赖。截图、壁纸、SSHFS 使用固定提交的 [peer](https://github.com/crli-idea/PlugHelm/tree/main/libs/peer)，托盘自行实现协议。构建无需预先检出或编译管理器。

联调需要 Python 3 和[单独构建的 PlugHelm](https://github.com/crli-idea/PlugHelm#独立构建)。以下示例从 `PlugHelm/plugins/TrayGroups/` 执行，可将路径换成任意位置的可执行文件：

```powershell
$PlugHelm = (Resolve-Path ..\..\target\release\plughelm.exe).Path
python integration/check.py $PlugHelm capture
```

将 `capture` 换成 `wallpaper` 或 `sshfs` 可单测对应插件；省略插件名会联调三个服务，需要先分别构建。托盘的交互桌面测试见 [TrayGroups 说明](tray/README.md#端到端验证)。

部署时仅把选中插件的 `plugin.yml`、对应可执行文件和必要资源放入运行根目录的 `plugins/<id>/`，按各插件说明启用。升级时保留 `config.yml` 和 `data/`。

## 开发

- [仓库边界](AGENTS.md) · [开发规范](https://github.com/crli-idea/PlugHelm/blob/main/docs/development.md) · [公开协议](https://github.com/crli-idea/PlugHelm/blob/main/docs/protocol.md)
- 旧版独立 C++ 软件可从[历史发布](https://github.com/crli-idea/TrayGroups/releases)获取。
