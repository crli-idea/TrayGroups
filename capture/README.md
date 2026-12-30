# 定时截图

Windows x64 可信原生插件，通过公开的常驻子集 v1 在共享 Runtime 中运行。windows-sys 用于按物理像素采集桌面、检查会话和显示原生设置，serde 与 serde_yaml_ng 读取独立配置，png 按行编码，避免在内存中保留整张桌面。无需单独进程、网络服务或 WebView。

在 PlugHelm 选择「定时截图 → 截图设置」，也可以从 P 的右键菜单打开。勾选定时、修改间隔或路径，点「保存」。设置页显示下一次时间、文件名示例及最近结果。关闭窗口不会停止定时任务；暂停、恢复持久化，暂停时仍能手动截图。手工修改配置后用「重新读取配置」。存在未保存草稿或磁盘配置变动时先处理冲突。

[业务模块](src/service.rs)持有定时计划、最近结果和生效配置。[设置窗口](src/window.rs)首次打开才创建，关闭后隐藏并停止刷新，插件停止时销毁。隐藏的草稿不阻挡暂停、恢复或重载。重复打开已有窗口保留草稿，关闭后再开读取已保存的值。

插件目录下的 config.yml 和 app/ 同级。相对目录以此插件目录为起点；要沿用旧目录可填绝对路径。默认示例：

~~~yaml
enabled: true
interval_minutes: 10
output_directory: Captures
file_name_format: HH-mm
~~~

每天从本地零点开始对齐，间隔范围 1–1440 分钟。启动时等待下个边界；睡眠错过或锁屏跳过，不补拍。默认路径 Captures/yyyy-MM-dd/HH-mm.png；同名追加 _2、_3。文件名支持 yyyy、MM、dd、HH（24 小时）、hh（12 小时）、mm、ss、fff 和引号内固定文本。多屏按 Windows 物理位置拼接，空隙留黑。每次保存前后检查桌面可用性，不写入剪贴板。

## 独立验证

在仓库根用 Windows x64 Rust 和 windres 或 rc.exe，仅需本目录，首次构建需要 Cargo 下载固定版本的公共 UI 库。运行包只需 app/plugin.yml 和 app/capture.dll；同级个人设置不随程序更新。

~~~powershell
cargo build --release --locked --manifest-path capture/Cargo.toml
cargo test --release --locked --manifest-path capture/Cargo.toml
cargo clippy --release --locked --all-targets --manifest-path capture/Cargo.toml -- -D warnings
python -B capture/test/check.py <已构建的Core目录> <实际产物目录>/release/capture.dll
~~~

测试在临时目录启动独立管理器和 Runtime。可加 --folder 检查目录按钮；解锁时加 --desktop --clock，用 Pillow 解码临时 PNG 和验证关窗后的真实分钟边界；锁屏时用 --locked --clock 验证跳过。不要同时指定两种会话。测试退出后回收临时图片。
