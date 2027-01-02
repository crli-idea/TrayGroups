# Lock Finder

`lockfinder` 是 Windows x64 插件，用 Windows Restart Manager 识别正在访问目标目录或文件的进程。

插件读取自己的数据目录中的 `config.yml`。

```yaml
path: C:\path\to\folder
```

`path` 可以是文件或目录。相对路径以插件数据目录为起点。配置缺失时，插件扫描自己的程序目录。

`scan` 动作返回 JSON 字符串，内容包含目标路径和占用进程的名称、PID、可执行路径。Restart Manager 无法识别内核句柄或权限不足的进程时，结果可能为空。

`kill` 动作会先重新扫描，然后尝试结束所有识别到的占用进程。它不会请求 UAC 提权。权限不足、进程已退出和当前插件自身会出现在 `failed` 数组中，管理员权限由用户按需提供。

```powershell
cargo test --locked --manifest-path lockfinder/Cargo.toml
cargo build --release --locked --manifest-path lockfinder/Cargo.toml
```
