# TrayGroups v1.0

TrayGroups 是 PlugHelm 的独立插件仓库，提供五个 Windows x64 `kind: process` 插件。

- `capture` 提供定时截图、手动截图和截图目录操作
- `tray-manager` 提供托盘图标分组、隐藏、恢复和设置
- `wallpaper` 提供显示器识别、壁纸和方向设置
- `sshfs` 提供 SSHFS-Win 网络盘检测和恢复
- `lockfinder` 识别目录或文件被哪些 Windows 进程访问

每个插件独立拥有自己的 `plugin.yml`、程序、配置、数据和业务日志。插件通过 PlugHelm v1.0 JSONL 进程协议启动、调用和停止，标准输出只写协议响应，调试日志写标准错误或插件自己的数据目录。

## 构建

需要 Windows x64 Rust GNU、GCC 和 `windres`。

```powershell
$env:CARGO_TARGET_DIR = Join-Path $PWD 'target'
cargo build --release --locked --manifest-path capture/Cargo.toml
cargo build --release --locked --manifest-path tray/Cargo.toml
cargo build --release --locked --manifest-path wallpaper/Cargo.toml
cargo build --release --locked --manifest-path sshfs/worker/Cargo.toml
cargo build --release --locked --manifest-path sshfs/Cargo.toml
cargo build --release --locked --manifest-path lockfinder/Cargo.toml
```

每个进程入口都接受公开 JSONL 请求。独立测试目录中应使用 PlugHelm Core 的 `--root` 参数启动真实插件，不要把程序文件复制到用户的生产目录。

## 发布

```powershell
python -B release/package.py v1.2.1
python -B release/test_tree.py target/dist
```

每个 ZIP 只包含自己的 `plugin.yml`、入口程序和必要的只读资源。发布脚本在关闭 ZIP 后计算完整 SHA-256。
