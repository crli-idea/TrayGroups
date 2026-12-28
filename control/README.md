# 插件管理

Windows x64 GPUI 管理窗口，协议 2，按需打开。可双击安装包中的 control.exe，或从托盘启动。正常关窗发送绑定当前实例的 idle；用户显式停止仍需先 start。界面为操作方，组结构由管理器提交到 control.settings.groups。调整插件归属不修改插件 ID 或 data。

在插件仓库根执行：

```powershell
cargo build --release --locked --manifest-path control/Cargo.toml
python integration/windows.py $PlugHelm
```

集成测试需要一并构建 CLI、Update、Wallpaper 和 Capture，使用隔离目录。单插件试用见根 README。受管命令：control.open 可带 select（插件 ID 或 / 开头的组路径）；control.tree 返回组声明。选中组可新建、重命名、移动、删除；选中成员可拖到目标组或在“更多操作”中选择目标分组。对已停用插件修改设置可选择暂存，启动时校验。

## GPUI 工作台

按需启动的 Windows x64 管理界面采用 GPUI Kit 1.0.0（MSVC、D3D11），统一处理可滚动的分组表、输入法、拖放、样式和交互。原来的固定 Win32 控件布局难以支持三栏自适应；代价是增加渲染、字体和组件依赖，窗口打开的专用工作集会超过 7 MiB。仅 control 引入；常驻管理器、CLI 和更新服务不链接 GPUI。保留 PlugHelm UI 的声明模型与字段校验。

使用 Windows MSVC Rust 工具链、C++ Build Tools 和 Windows SDK。从插件仓库根执行上方命令，标准 Cargo 输出位于 target/release。其他插件仍可使用各自原工具链。管理窗口需要运行中的 daemon 或 serve --local 和经用户授权的 control 入口。双击 control.exe 与托盘复用同一受管窗口。位置记录在 data/control/workbench.json。

- 插件管理：在左侧选择分组、右键管理或拖放。搜索按名称、ID、PID、组名过滤，过滤时禁止直接批量处理。组清单可以含未安装项；安装数只统计本机已安装插件。运行中指协议就绪，不表示网络已经连接。
- 命令行：内嵌终端只解析 ph 命令，和独立 ph 共用 kit 的语法和操作，使用当前管理入口权限。命令与输出只留在窗口内存，quit 返回首页。独立 cli.open 可在没有管理窗口时使用。
- 安装与更新：需要已运行的更新服务。来源、签名公钥或清单 SHA256 由用户配置，未检查显示破折号。更新、安装、卸载或回滚须确认。独立 update.open 使用轻量原生窗口。
- 桌面回归：integration/windows.py 在临时目录启动正式宿主，通过窗口消息点击并从 CLI、配置和安装目录核对结果。需要交互式桌面，先关闭其他管理和更新窗口。
