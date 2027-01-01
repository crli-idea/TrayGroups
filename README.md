# TrayGroups

TrayGroups 提供四个 PlugHelm 桌面插件：

- tray：托盘图标分组、折叠、点击和恢复。
- capture：整点定时截图、手动截图和多屏 PNG 合成。
- wallpaper：显示器识别、壁纸和方向设置。
- sshfs：SSHFS-Win 网络盘检查与恢复。

每个插件独立构建和测试。源码可内联或引用子清单，当前根 [plugin.yml](plugin.yml) 引用[桌面](desktop/plugin.yml)和[网络](network/plugin.yml)。打包后只有一份发行 plugin.yml，组合 ZIP 相对所在节点包含完整子树，独立 ZIP 可单独更新。每个 ZIP 关闭后计算整个文件的 SHA-256。

在 PlugHelm 的“安装与更新”中输入仓库地址，选择整组或单包。本地唯一描述在 data/plugin.yml；程序位于 plugins/TrayGroups/，用户数据位于 data/TrayGroups/。已有环境不要直接解压覆盖平台清单。启动参数为数据目录、NUL、程序目录。

单个插件修改只构建和测试该插件；修改公共协议或 UI 依赖时才扩大测试范围。临时构建产物放在临时目录，不提交日志、截图、可执行文件或缓存。
