# TrayGroups

[PlugHelm](https://github.com/crli-idea/PlugHelm) 的 Windows 插件集合。每个插件独立构建、单独运行，可以只装需要的插件。管理器、通用通信库和协议由 PlugHelm 仓库维护。

| 插件 | ID | 功能 |
| --- | --- | --- |
| [TrayGroups](tray/README.md) | `tray` | 托盘图标分组、点击转发和退出恢复 |
| [定时截图](capture/README.md) | `capture` | 按本地时间对齐，合并多屏并按日期保存 PNG |
| [显示器壁纸](wallpaper/README.md) | `wallpaper` | 按设备或分辨率匹配图片，预览并应用 |
| [网络盘恢复](sshfs/README.md) | `sshfs` | 检查并恢复当前用户保存的 SSHFS-Win 密钥映射 |

插件管理界面（`control`）也归本仓库开发，目前尚未实现。已有插件只使用协议 v2，通过 PlugHelm 的 `serve` 接口管理。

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
