# Capture

`capture` 是 PlugHelm v1.0 Windows x64 process 插件。

它通过 JSONL 动作提供 `settings`、`now`、`open`、`pause`、`resume` 和 `reload`。`ui.open` 映射到插件自己的设置窗口，`ui.close` 关闭设置窗口。

配置、截图和业务日志只写入插件自己的数据目录。无界面业务状态仍由插件进程维护，停止时释放窗口线程、定时器和桌面资源。

```powershell
cargo test --locked --manifest-path capture/Cargo.toml
cargo build --release --locked --manifest-path capture/Cargo.toml
```
