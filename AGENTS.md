# TrayGroups 插件仓库

遵循 [PlugHelm 开发规范](https://github.com/crli-idea/PlugHelm/blob/main/docs/development.md)。本仓库仅在各插件 README 中补充业务说明和验收要点。collections/ 发布初始分组。kit/ 只放多插件共用的客户端和视图代码，不得成为宿主依赖或常驻服务。

- 本仓库负责业务插件及其界面、资源、清单、文档和测试。托盘、截图、壁纸、SSHFS 以及后续插件管理界面均在这里开发。管理器、通用库和协议由 [PlugHelm](https://github.com/crli-idea/PlugHelm) 维护，不在本仓库复制、打补丁或启动旧宿主。
- 每项功能位于 `<id>/`，独立构建和运行。只用[公开协议](https://github.com/crli-idea/PlugHelm/blob/main/docs/protocol.md)，不能直接导入其他插件、访问其私有数据或控制其进程。可选依赖固定版本，不依赖开发者的绝对路径、相邻源码或未提交的本地改动。
- 仅管理器写共享 `config.yml`。插件定义自己的业务配置、校验和私有数据，升级不得覆盖用户分组、恢复记录、截图或其他设置。管理界面也须经授权的通用入口提交操作。
- 单插件变更只构建和测试相关插件；涉及跨插件协作、通用依赖或协议时扩大到受影响范围。先测试命令和状态，再检查界面可见结果。按[PlugHelm 验收要求](https://github.com/crli-idea/PlugHelm/blob/main/docs/acceptance.md)使用真实管理器和隔离目录，记录通过、失败和未覆盖的范围。
- 提交前检查 Rust 格式与 Clippy。插件专属测试放 `<id>/test/`，共享测试入口和组合用例放 `integration/`，临时产物放 `target/`。不提交个人数据、日志、可执行文件。本阶段不自动安装、打标签或发版。
