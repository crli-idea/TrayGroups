# Tray Manager

`tray-manager` 是 PlugHelm v1.0 Windows x64 process 插件。

它通过 JSONL 动作提供托盘图标分组、刷新、恢复和设置。插件自己拥有 Explorer 托盘扫描、隐藏恢复 journal、窗口和点击回调。

```powershell
cargo test --locked --manifest-path tray/Cargo.toml
cargo build --release --locked --manifest-path tray/Cargo.toml
```

真实 Explorer 图标测试必须在 Windows 隔离目录运行，不能用 headless 单元测试替代。
