# TrayGroups

TrayGroups 提供四个 PlugHelm 桌面插件：

- tray：托盘图标分组、折叠、点击和恢复。
- capture：整点定时截图、手动截图和多屏 PNG 合成。
- wallpaper：显示器识别、壁纸和方向设置。
- sshfs：SSHFS-Win 网络盘检查与恢复。

每个插件独立构建和测试，独占自己的 config.yml、data/ 和日志。运行目录中只放 plugin.yml、入口 DLL、资源和 release.json；不使用 checksums.json、公钥、私钥、签名文件或授权表。

插件清单可以声明发布来源：

    metadata:
      distribution.source: github:crli-idea/TrayGroups
      distribution.asset: TrayGroups-windows-x64.zip

更新由独立 update App 负责。它根据来源下载，检查插件 ID、平台、ABI、包结构和 release.json 中的 SHA-256，然后停止目标插件、替换 app/ 并在失败时回滚。Core 不联网、不安装、不更新。

单个插件修改只构建和测试该插件；修改公共协议或 UI 依赖时才扩大测试范围。临时构建产物放在临时目录，不提交日志、截图、可执行文件或缓存。
