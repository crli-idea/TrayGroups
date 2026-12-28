# 插件管理

Windows x64 原生管理窗口，协议 2，按需打开。可双击安装包中的 control.exe，或从托盘启动。正常关窗发送绑定当前实例的 idle；用户显式停止仍需先 start。界面为操作方，组结构由管理器提交到 control.settings.groups。调整插件归属不修改插件 ID 或 data。

在插件仓库根执行：

```powershell
cargo build --release --locked --manifest-path control/Cargo.toml
python integration/windows.py $PlugHelm
```

集成测试需要一并构建 CLI、Update 和 Capture，使用隔离目录。单插件试用见根 README。受管命令：control.open 可带 select（插件 ID 或 / 开头的组路径）；control.tree 返回组声明。选中组可新建、重命名、移动、删除；选中成员可拖到目标组或输入目标路径移至。对已停用插件修改设置可选择暂存，启动时校验。
