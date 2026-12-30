# Windows 原生窗口

四个应用的 layout.rs 使用 PlugHelm 可选的 dialog-layout。开发时从已取得的布局工具包执行以下命令；只在布局变动时需要生成器。使用同一命令加 --check 验证。工具路径自选，不是 Cargo 依赖。

~~~powershell
python -B -X utf8 "$UiTools/generate.py" --shared-adapter kit/native/resize.rs tray/layout.rs capture/layout.rs wallpaper/layout.rs sshfs/layout.rs
~~~

保留各自的 layout.rc、layout_resize.rs 和共用的 resize.rs。静态库提供主题、模块句柄和字符串转换。window.rs 将每个 DLL 自己的原生实例上下文、消息泵和生成的布局连接起来。GWLP_USERDATA 留给缩放适配器，托盘列表编辑标志使用 DWLP_USER。托盘弹出面板仍使用系统通知区图标尺寸。

窗口按需创建，关闭隐藏，重开丢弃草稿，应用停止时释放。默认缩放取自授权的 ui.dpi.v1 只读查询；未绑定则跟随系统。组合中按应用设置 access: [call] 和 bindings: {ui.dpi.v1: 提供方ID}。统一在公共窗口层读取默认值，不在每个窗口添加设置项，不读写单独的缩放文件。Ctrl+滚轮或 Ctrl 加减号临时缩放，Ctrl+0 重置。生成物随源码构建，无额外进程或 DLL。

在交互桌面关闭其他托盘管理实例后，运行 python -B integration/dpi.py <Core产物目录> <四个DLL和SSHFS助手目录>，用独立提供方验证默认值切换、缩放和重开。可在末尾指定一个或多个应用目录名缩小范围。
