# TrayGroups 设置页对比实验

仅运行测试进程，不读写用户配置。打开 [离线实测报告](../build/ui/index.html) 查看五张实拍图和每轮数据。[架构建议](Architecture.md) 区分了原型能力与后续接入方案。二进制、截图和数据不进 Git。

## 命令行和图形表单

只试截图配置需要项目的 MinGW64、libyaml 和 Python，无需下载其他 UI 工具包。仓库根目录执行：

```powershell
python -B test/ui/Build.py Form
python -B test/ui/LabTest.py
$lab = '.\test\build\ui\CaptureLab.exe'
& $lab schema
& $lab show
& $lab set --dry-run interval_minutes=15
& $lab set interval_minutes=15 'output_directory=D:\测试 图片'
& $lab edit
```

仅 edit 加载 Form/sample.dll。保存到测试程序旁的 capture-demo.yml，重新运行 show 查看。配置命令输出 JSON；退出码 0 为成功（包括取消），2 为用法或字段错误，3 为读取或窗口错误，4 为配置事务失败。错误输出到 stderr。间隔和其他字段的值均以字符串返回。

[Fields.h](Fields.h) 共用键名、标签、默认值与校验。[Lab.cpp](Lab.cpp) 复用正式配置事务；窗口只编辑草稿。测试覆盖无界面 DLL、中文路径、取消、批量校验、重复字段、同插件冲突及其他节点与注释保留。测试程序不执行截图或创建截图目录，未实现正式版的全部路径和文件名验证，也未连接常驻实例。此处命令不属于正式 TrayGroups.exe。

## 在 Windows x64 仓库根目录复现

需要项目的 MSYS2 MinGW64（本次 GCC 15.2，含 libpng、zlib、pcre2、xz、zstd 等静态库）、Ninja、7-Zip、VS 2022 C++ Build Tools、Windows SDK、Python 3.12+ 及 Pillow、zstandard。可用独立虚拟环境。Prepare 按 hashes.txt 校验依赖，静态编译 libui-ng，解压 wxWidgets 和 Slint，不运行 SDK 安装程序。

```powershell
python -B test/ui/Prepare.py
python -B test/ui/Build.py
python -B test/ui/LabTest.py
python -B test/ui/Run.py --photos
python -B test/ui/Run.py --keep
python -B test/ui/Run.py
python -B test/ui/Report.py
python -B test/ui/Run.py --preview Slint
```

可选名称：Win32、Form、libui、wx、Slint。Build.py 可附加需要重建的名称。不要将样例 DLL 安装到正式 plugins。独立宿主走 V1 的 start/stop，另用实验专属的 ShowSettings 导出调用模态页面。样例分别使用 Windows 对话框、字段表生成 Win32 控件（借鉴属性表思路，未引入 OBS）、libui-ng 43ba1ef、wxWidgets 3.2.10 和 Slint 1.19.1 Fluent 软件渲染。Slint 用 MSVC /O1，其余用 MinGW -Os。没有测把事件循环嵌入常驻属性页，也没有测各框架完整截图功能。

Run.py --preview 只在内存中编辑测试值，退出即丢弃，不使用 CaptureLab 的文件。

## 测量

每套方案三个新进程，各十轮装卸，交替测试保存、取消和读取上一轮值，验证中文路径。通过控件消息或回调触发，不模拟真实鼠标。另一个进程加载一次、连续开关十次。自动测试使用独立线程桌面。窗口显示约 500 ms 后测量；关闭后、卸载后是即时读数，不等同峰值或泄漏。DLL 仍在时继续处理消息并复查，最长约 1 秒。实拍单独运行，Win32、表单、wx 和 libui 用 PrintWindow 采集客户区，Slint 用窗口快照。基于项目 NativeResources 的进程专用工作集口径，不能与生产进程内存直接相加。分发体积含附带的工具库，不含系统、编译器运行时和测试宿主。

本机样本（MiB，首开和第十次重载为三进程中位数；不等于常驻应用内存）：

| 方案 | 首开 | 第十次重载开窗 | 保持加载第十次开窗 | 分发体积 |
|---|---:|---:|---:|---:|
| Win32 RC | 3.19 | 3.45 | 3.30 | 0.22 |
| 字段表 Win32 | 3.26 | 3.52 | 3.23 | 0.22 |
| libui-ng | 3.32 | 3.73 | 3.24 | 1.13 |
| wxWidgets | 3.84 | 4.16 | 3.88 | 7.71 |
| Slint Fluent | 5.64 | 9.33 | 5.85 | 28.60 |

libui-ng 的 30 次卸载都需要等待，随后均解除映射。Slint 在反复重载时超出 7 MiB 目标，保持加载时未超出；单凭工作集增长不能认定泄漏。

## Linux 源码复用

WSL Ubuntu 22.04、g++ 11.4，libui-ng 使用同一份 ui.h；wx 使用 Debian wxGTK 3.2.8 头文件（Ubuntu 版 3.0.5 缺 FromDIP）；Slint 用 Linux x64 SDK 1.19.1 的 slint-compiler 生成 Settings.h。三份样例均可编译为目标文件。Case.h 在 Linux 下省略 Windows DLL 入口。没有链接或运行 Linux 图形会话。Win32 与 Form 样例的控件及资源模板都需要重写。

```sh
# 下列变量指向本地对应 SDK，输出仍放在 test/build/ui
g++ -std=c++20 -c test/ui/Libui.cpp -I"$LIBUI" -o test/build/ui/libui.o
g++ -std=c++20 -c test/ui/Wx.cpp $(wx-config --cxxflags) -o test/build/ui/wx.o
"$SLINT/bin/slint-compiler" --style fluent -o test/build/ui/Settings.h test/ui/Settings.slint
g++ -std=c++20 -c test/ui/Slint.cpp -Itest/build/ui -I"$SLINT/include/slint" -o test/build/ui/slint.o
```
