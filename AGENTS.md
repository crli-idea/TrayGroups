# TrayGroups 插件规范

TrayGroups 维护桌面功能插件：tray、capture、wallpaper 和 sshfs。每个插件独立构建、独立测试、独占自己的 config.yml、data/ 和日志。PlugHelm Core、Manager、Runtime 和通用 UI 库由 PlugHelm 仓库维护，本仓库不复制它们的源码。

## 插件边界

- 每个插件目录只包含本插件的业务代码、plugin.yml、资源、README 和测试。
- 插件通过公开 ABI、动作和能力协作，不硬编码其他插件的路径、进程名或实现。
- 插件界面与业务分离：业务先做无界面测试，窗口只负责输入和展示。
- 只修改受影响的插件；跨插件契约变化才扩大测试范围。
- 不要求用户手工编辑平台配置，不要求预登记 ID、路径、版本或哈希。

## 发行与更新硬性规则

- 运行目录、plugin.yml 和发行配置中不得出现 checksums.json、Ed25519、公钥、私钥、签名文件、签名字段、授权表或审批表。
- 根 plugin.yml 的 children 递归定义发行树，path 相对父节点；插件自身 plugin.yml 决定 ID、版本和来源。构建计划不重复维护成员、版本和安装位置。
- 最新正式 Release 提供完整 index.yml 和所有插件的独立 ZIP，单包只含 app/ 下的清单、入口和所需文件。关闭每个 ZIP（含组合包）后按整个文件计算 SHA-256，写在 ZIP 外的索引里。先核对 ZIP，再解压；不记录包内逐文件摘要。
- metadata.distribution.source 使用 github:owner/repository 描述来源；可选 metadata.distribution.asset 描述资产名。Core 不联网，插件不硬编码其他仓库地址。
- update 是独立 App，负责查询来源、下载、检查包结构、插件 ID、平台、ABI 和 SHA-256，停止目标插件后替换并回滚。更新 Core 或自身时使用短生命周期辅助进程。
- 不把更新、安装、回滚、网络下载或发布逻辑塞进插件业务代码或 PlugHelm Core。

## 测试

跨平台逻辑的 Linux 测试统一在 Docker Linux 容器内执行，基准为 Ubuntu 22.04 x64。WSL 只用于调用 Docker，不直接作为验收环境。Windows 专属 DLL、原生界面、桌面和系统集成在 Windows 隔离目录另验，分开记录结果。

修改单个插件时，只构建和测试该插件；修改公共协议或 UI 依赖时，才扩大到受影响范围。正式测试使用隔离目录和真实进程，记录通过、失败和未覆盖范围。临时产物放在临时目录，不提交日志、截图、可执行文件或构建缓存。

Windows 整套稳定空闲专用工作集上限为 100,000,000 字节，按 PlugHelm 验收口径测量。
