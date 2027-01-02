# SSHFS

`sshfs` 是 PlugHelm v1.0 Windows x64 process 插件，附带隔离的 `sshfs-io.exe` helper。

它通过 JSONL 动作提供网络盘设置和检测。helper 负责可能阻塞的网络 I/O，插件进程负责配置、策略、日志和生命周期清理。

```powershell
cargo build --release --locked --manifest-path sshfs/worker/Cargo.toml
cargo test --locked --manifest-path sshfs/worker/Cargo.toml
cargo build --release --locked --manifest-path sshfs/Cargo.toml
cargo test --locked --manifest-path sshfs/Cargo.toml
```
