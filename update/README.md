# 安装与更新中心

独立的 update.open 窗口与 GPUI 控制面板共用策略校验和协议命令，分别使用自己的本地入口授权；后台 update 服务承担检查、下载、安装、更新、卸载和回滚。关闭页面不停止任务。适用于 Windows x64 的 PlugHelm 协议 2 组合。GitHub 传输使用系统 curl.exe，不向管理器引入网络依赖。ring 提供 SHA-256 和 Ed25519 校验，GNU 工具链构建还需 C 编译器和 ar。

```powershell
cargo build --release --manifest-path update/Cargo.toml --locked
python integration/official.py $PlugHelm
python update/test/handoff.py $PlugHelm $NewerPlugHelm
```

第一项集成测试需 Python cryptography，用临时密钥检查签名，还需构建 cli、control、capture、wallpaper 和 update。第二项只在临时目录使用两份不同版本的管理器验证升级和回退。独立试用见根 README；启用后启动此服务，调用 update.list、update.check、update.history。单次更新在后台执行，queued 只表示接收；以 update.list 的 busy、progress、items、message 和历史为准。停止 update 前等待 busy=false。

## 来源与授权

默认 24 小时检查一次，只处理有来源的项目，不自动安装。设置保存在 update.settings 的 manager 或 plugins.<id> 下：source 取本地绝对目录或 github:组织/仓库；pin 为锁定的三段版本；auto_update 默认 false。公钥填 32 字节 Ed25519 公钥的十六进制串，或填预先核对的清单 SHA256。两项均设置时同时验证。固定散列只信任该单次清单；无人值守连续更新应使用独立保管的签名密钥发布。

来源目录或 GitHub 最新 Release 中包含 <id>.json（管理器用 manager.json）。签名模式附加 <id>.sig：对 JSON 原始字节签名的 64 字节二进制。清单示例：

```json
{"id":"example","version":"1.2.0","platform":"windows-x64","protocol":2,
 "files":[{"path":"plugin.yml","asset":"example-plugin.yml","sha256":"64位十六进制"},
          {"path":"example.exe","asset":"example.exe","sha256":"64位十六进制"}]}
```

每个文件都要声明，含 ui.yml、资源等。path 是安装包内的相对位置，asset 是来源中的文件名。管理器包只包含 plughelm.exe。目标大小上限为 256 MiB，包目录替换前先在 data/update 下准备并校验；不移动个人数据。卸载也保留旧包，可回滚最近一次备份。失败或未完成的记录见 data/update/history.log 和 packages。

管理器及更新器自身须在 daemon 模式下更新。外部收尾进程等待旧管理器退出、替换、重启并检查更新服务就绪；若启动失败则恢复旧包。核心组件的替换会结束当前任务进程，建议逐个执行，重启后查看历史再继续。

update.list 逐项返回 configured（已填来源和校验信息）、backup（可回滚），检查发现新版时返回 upgrade_available。来源配置变化后旧检查结果失效。
