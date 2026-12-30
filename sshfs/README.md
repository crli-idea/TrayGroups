# SSHFS 网络盘（Windows x64）

PlugHelm 原生常驻 v1。只读发现当前用户在 Windows 保存的 SSHFS-Win 密钥映射（sshfs.k、sshfs.kr，支持自定义端口和子目录）。不创建任意新映射，不接管 SMB、WebDAV 或密码映射。设置页首次打开时创建，关闭后继续检测，停止插件回收线程和正在运行的检测任务。

双击插件打开设置。默认每 60 秒检测，**自动恢复默认关闭**。首次保存后，插件目录（与 app/ 同级）的 config.yml 示例：

    auto_repair: false
    interval_seconds: 60
    failure_threshold: 3

间隔 5–3600 秒，阈值 2–10 次。未保存的草稿不影响监测。手工改动后须重启实例；保存时发现外部修改会拒绝覆盖。logs/sshfs.log 仅写时间、盘符、结果、错误码和连续失败数，按大小轮转。

- 会话未解锁、磁盘被其他卷占用、仅权限错误等情况不重挂。正常读取会清零累计失败。启用自动恢复后，仅连续传输失败或缺失达到阈值才重试，失败冷却从 60 秒倍增至最多 600 秒。「重连所选」仅处理选中且达到阈值的映射，也遵守冷却和安全检查。
- 仅使用系统 OpenSSH 的非交互 SFTP、公钥和已信任的主机记录进行预检。已有映射还须复查不可读、卷和连接一致、相关进程 I/O 空闲。无法确认时推迟，不强制断开，不删除保存记录。重新挂载后先显示等待复查，下一次实际读取成功才显示正常。持续阻塞的驱动可能导致复查超时，不能保证自动修复。
- 每个盘同一时间最多一项任务。临时辅助程序隔离可能阻塞的网络 I/O，检测超时 3 秒，重连超时 28 秒。辅助程序与 DLL 一起交付，DLL 用 SHA-256 校验与构建时的文件一致。serde_json 用于临时进程的标准输入，目标不通过命令行传给该进程。无新增常驻服务。界面复用 PlugHelm 的 dialog-layout，数据与业务由本插件维护。

## 构建与检查

需要 Windows x64 Rust GNU 和匹配的 GCC、windres。在 TrayGroups 根目录运行，两个清单须共用同一目标目录、同一 profile，先构建辅助程序。工具链未提供 cargo-fmt 时直接使用 rustfmt。

~~~powershell
$env:CARGO_TARGET_DIR = Join-Path $PWD 'target'
cargo build --release --locked --manifest-path sshfs/worker/Cargo.toml
cargo build --release --locked --manifest-path sshfs/Cargo.toml
cargo test --release --locked --manifest-path sshfs/worker/Cargo.toml
cargo test --release --locked --manifest-path sshfs/Cargo.toml
python -X utf8 -B sshfs/test/check.py $CoreDir "$env:CARGO_TARGET_DIR/release/sshfs.dll"
~~~

将 plugin.yml、sshfs.dll、sshfs-io.exe 一起放在隔离目录的 plugins/组/sshfs/app/。$CoreDir 提供独立的 plughelm.exe 和 plughelm-runtime.exe。测试用临时配置只放入测试包，检查无界面启动、设置、关闭与回收；不主动断开真实磁盘。锁屏只验暂停，不代表真实重连通过。

可在检查命令末尾追加独立构建的管理视图 plugin.yml 与入口 DLL 路径（需要 PyYAML），验证嵌套分组、双击打开当前实例的设置和重启后配置保留。解锁且映射正常时会等待关窗后的两次实际读取，不启用自动恢复。
