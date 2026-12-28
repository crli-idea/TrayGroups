# SSHFS 网络盘恢复

仅处理当前 Windows 用户在 HKCU/Network 下已保存的 SSHFS-Win 密钥映射（sshfs.k、sshfs.kr），不处理物理磁盘、SMB、WebDAV 或密码映射。需要 WinFsp、SSHFS-Win 及已能非交互连接的 Windows OpenSSH SFTP。插件不保存账号密码或密钥。drive 和 remote 同为空时动态发现，也可同时指定盘符和已保存的 UNC 目标，二者必须匹配。

默认每 15 秒检查，auto_repair 为 false 时只监测。未挂载时先做目标复核与 SFTP 连通性确认；已挂载时须累积三次网络故障或超时，复核原卷及映射、检查传输是否空闲，才申请非强制重连。保留已保存的连接，不结束其他进程。每盘尝试后冷却 10 分钟。访问被拒、会话锁定、其他设备占用或映射变化不会授权断开。

sshfs.status 查询各盘、失败次数和最近状态；sshfs.check 提前触发检查；sshfs.repair 允许本轮尝试修复，仍受保护条件限制。操作异步，只有 readable 表示已读到目录。测试先用 auto_repair: false。

## 独立构建和测试

在仓库根目录使用[已构建的 PlugHelm](../../README.md#构建与联调)（先设置 `$PlugHelm`）。下列 JSON 逐行输入，每次等返回再执行下一步。持续使用请改用持久化根目录。

```powershell
cargo build --release --locked --manifest-path plugins/sshfs/Cargo.toml
cargo test --release --locked --manifest-path plugins/sshfs/Cargo.toml
python test/services/check.py $PlugHelm sshfs
$root = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
$pkg = New-Item -ItemType Directory -Path "$root\plugins\sshfs" -Force
Copy-Item target/release/drive-watch.exe, plugins/sshfs/plugin.yml -Destination $pkg.FullName
& $PlugHelm --root $root serve
```

```json
{"id":1,"op":"stage","plugin":"sshfs","revision":0,"patch":{"auto_repair":false}}
{"id":2,"op":"enable","plugin":"sshfs","revision":1}
{"id":3,"op":"start","plugin":"sshfs"}
{"id":4,"op":"call","command":"sshfs.status"}
{"id":5,"op":"stop","plugin":"sshfs"}
{"id":6,"op":"exit"}
```

[管理器集成测试](../../test/services/check.py) 无包名时覆盖三个插件及组合隔离。指定 --desktop 时用 Pillow 验证真实桌面 PNG；临时截图随测试目录清理。
