# TrayGroups v1.0 插件规范

TrayGroups 维护四个独立的 PlugHelm v1.0 process 插件。插件负责业务、配置、数据、日志、UI、平台实现、线程、子进程和资源清理。PlugHelm Core 只提供公开清单、JSONL 生命周期和平台诊断。

## 插件边界

- 每个插件独立构建、独立测试、独占自己的 `plugin.yml`、程序、只读资源、配置、数据和日志。
- 每个插件使用 `kind: process` 和公开 JSONL 协议。标准输出只写协议响应，调试日志写标准错误或插件自己的数据目录。
- 插件不得依赖 PlugHelm Core 的内部 Rust 类型、安装路径、进程关系、内部日志格式或其他插件私有目录。
- 业务逻辑先做无界面测试。窗口、托盘、文件选择器和 Web 服务由插件创建和释放。
- 插件停止前必须释放窗口、线程、定时器、回调、子进程、临时文件和网络资源。

## 清单和目录

- 每个插件包只包含自己的 `plugin.yml`、入口程序和必要的只读资源。
- 可运行节点必须声明 `id`、`name`、`version`、`kind`、`platform`、`arch`、`protocol`、`entry` 和 `actions`。
- `entry` 必须是插件目录内的单层可执行文件名。不能从文件名或父目录推断 `kind`、平台或架构。
- 运行时数据只写入 `data/<path>/`。程序目录和 `plugin.yml` 不能被插件修改。
- 业务配置、业务数据和业务日志不能写入 PlugHelm Core 诊断日志。

## 公开动作

- `start`、`call`、`stop` 由 Core 负责路由。
- 插件动作必须定义输入、输出、失败结果和重复调用行为。
- UI 动作使用 `ui.open`、`ui.close` 和可选的 `ui.url`，并且必须同时写入 `actions`。
- `ui.open` 重复调用应激活已有界面。`ui.close` 必须释放插件创建的界面资源。

## 发布

- 每个平台和架构分别构建和发布独立 ZIP。
- ZIP 只包含 `plugin.yml`、程序和必要的只读资源。禁止源码、测试程序、Cargo 目标目录、个人配置、第二份清单、签名和授权文件。
- ZIP 关闭后计算完整 SHA-256。发布检查验证包内清单、入口文件、文件白名单和路径安全。
- Release Tag、发布计划版本和各插件清单版本必须一致。

## 测试

- Rust 单元测试先覆盖无界面业务、配置迁移、状态机、超时、取消、回滚和失败路径。
- Windows 隔离目录验证真实进程发现、启动、JSONL 动作、停止、窗口和桌面资源清理。
- Linux 逻辑测试在 Ubuntu 22.04 x64 Docker 中执行。Windows 原生 UI、Explorer、GDI、COM 和 SSHFS 集成单独在 Windows 验收。
- 测试产物放在临时目录，不提交日志、截图、可执行文件、ZIP 或构建缓存。
- 完成前分别记录清单、headless 生命周期、UI、平台和未覆盖范围。
