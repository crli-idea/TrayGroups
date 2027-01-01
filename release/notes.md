# TrayGroups · v4.2.1 · Windows x64

发行清单 plugin.yml 描述桌面和网络工具。使用 PlugHelm 的安装与更新选择 TrayGroups.zip 或独立 ZIP。整组替换以组包为准，保留个人数据。包含 data/plugin.yml 的完整示例包只供新目录使用，不覆盖已有环境。

本版为四个可运行插件补充显式 `arch: x86_64`，与 PlugHelm 的平台和架构校验保持一致。

托盘管理修复系统通知图标的路径核验：展开 `%SystemRoot%`、统一 Windows 路径前缀，并在注册快照路径不同的情况下继续进行通用 Shell 地址核验。没有针对具体程序名的特判。
