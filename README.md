# TrayGroups

TrayGroups 提供四个 PlugHelm 桌面插件：

- tray：托盘图标分组、折叠、点击和恢复。
- capture：整点定时截图、手动截图和多屏 PNG 合成。
- wallpaper：显示器识别、壁纸和方向设置。
- sshfs：SSHFS-Win 网络盘检查与恢复。

每个插件独立构建和测试，独占自己的 config.yml、data/ 和日志。app/ 下只放 plugin.yml、入口 DLL、辅助程序和必要资源。

仓库根 [plugin.yml](plugin.yml) 描述发行树。children 可以同时包含插件和子组，path 相对父节点，manifest 相对仓库根。多个顶层组并列时根只写 children。每次发布按树生成完整 index.yml，列出每个插件自身的版本、来源、安装目录和资产文件名。每个 ZIP 关闭后计算整包 SHA-256，下载后在解压前核对。

插件清单可以声明发布来源：

    metadata:
      distribution.source: github:crli-idea/TrayGroups
      distribution.asset: crli.capture.zip

将组合包中的 plugins/ 目录合并到 PlugHelm 的同名目录。单选截图时只取 crli.capture.zip，默认解压至 plugins/TrayGroups/desktop/capture/。新建的两个父组目录各需一个只写 name 的 group.yml（TrayGroups、桌面）。已有安装按实际位置替换 app/，保留同级 config.yml、data/、resource/ 和日志。

单个插件修改只构建和测试该插件；修改公共协议或 UI 依赖时才扩大测试范围。临时构建产物放在临时目录，不提交日志、截图、可执行文件或缓存。
