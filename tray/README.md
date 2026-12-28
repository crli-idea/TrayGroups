# TrayGroups · Windows x64 托盘分组

TrayGroups 是 PlugHelm 的可选插件，ID 为 `tray`，通过公开的 v2 协议与管理器通信。单独启动 tray.exe 不会注册 T。支持已实测的 Windows 10 x64 传统通知区工具栏；依赖 Explorer 非公开布局和注册快照，找不到工具栏时返回 unsupported_tray，不能据此保证其他系统版本可用。

## 组合菜单

使用独立运行目录和已授权的本地通道时，右键 T 按 collections 的树生成插件子菜单；传统托盘图标的分组、暂停、恢复仍在下方。各插件的 ui.yml 可声明设置入口和快捷命令。可在数据根下 data/tray/menus/<插件 ID>/ui.yml 覆盖菜单，在 data/tray/collections/<组路径>/ui.yml 覆盖组菜单，升级不会覆盖这些文件。隐藏菜单可设置 `menu: {visible: false}`。动作必须声明且已授权，动态加载失败保留原恢复操作。

## 操作

- 左键 T 打开或收起分组，Esc 关闭。面板只展示本插件折叠的图标。支持滚轮、单击、双击、右键。部分老式图标会临时借用系统溢出区位置，转发后重新折叠。
- 右键 T → 设置分组 → 选择图标，输入组名后回车保存。清空名称后回车解除分组。灰色项未通过核验、存在身份歧义，或已由其他程序隐藏。
- 右键 T 可手动刷新、恢复全部并暂停、恢复折叠或停止插件。停止不会禁用下次启动。要持续禁用，请使用管理器 disable。
- 匹配先尝试完整路径；同一程序多个图标时使用真实 GUID，或窗口类别与编号。宽泛规则遇到冲突不自动隐藏任何同名项。转发前再次检查图标和所属进程生命周期。

## 构建、加载与停止

从仓库根目录独立构建插件，使用[已构建的 PlugHelm](../README.md#构建与联调)（先设置 `$PlugHelm`）。试用目录须为空且可写，示例使用本地临时目录。运行期间同一 Windows 会话只允许一个 T。

```powershell
cargo build --manifest-path tray/Cargo.toml --release --locked
$root = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
$pkg = New-Item -ItemType Directory -Path "$root\plugins\tray" -Force
Copy-Item target/release/tray.exe, tray/plugin.yml -Destination $pkg.FullName
& $PlugHelm --root $root serve
```

在管理器中逐行输入，等每条返回后继续。正式使用应把运行目录放在独立的持久位置。已启用的插件在下一次 serve 时自动启动。

```json
{"id":1,"op":"list"}
{"id":2,"op":"enable","plugin":"tray","revision":0}
{"id":3,"op":"start","plugin":"tray"}
{"id":4,"op":"call","command":"tray.list"}
{"id":5,"op":"call","command":"tray.open"}
{"id":6,"op":"call","command":"tray.restore"}
{"id":7,"op":"call","command":"tray.resume"}
{"id":8,"op":"stop","plugin":"tray"}
{"id":9,"op":"exit"}
```

`tray.assign` 的 params 为 `{"key":"从 tray.list 返回的唯一键","group":"组名"}`，空组名表示取消。界面与调用使用相同的核验和保存逻辑。`tray.refresh` 重读分组并扫描。列表报告 verified、conflict、hidden、owned 等标志，过大的应答返回 response_too_large。

## 配置和恢复

| 根目录下的位置 | 所有者及用途 |
| --- | --- |
| config.yml | 管理器负责启用、修订和策略：fold 默认 true，interval_seconds 默认 15，可设 3–300。通过管理器 preview、commit、reload 修改 |
| data/tray/groups.yml | 插件自己的分组集合，键为图标身份，值为组名。支持最多 512 条，每组名最多 48 个字符。手动改动后先刷新再用菜单编辑 |
| data/tray/restore.json | 折叠前记录已核验的原本可见图标，恢复后删除。请勿在未恢复时移除该文件 |

正常停止或管理器管道断开时尝试恢复。插件被强制结束时无法即时清理，下次获准启动先重试遗留记录，再应用分组。若要只恢复不再折叠，在再次启动前通过管理器将 fold 设置为 false。产品目录和数据目录分离，更新包时保留 data/。

## 端到端验证

[托盘测试](test/check.py) 在可以独占 T 的交互桌面运行。先用 cargo test 和 cargo clippy 检查本包，再调用测试。需要 Python 3、MinGW GCC。测试通过真实管理器加载临时插件，创建三个可丢弃的图标，不读取个人分组。可选 `--explorer` 会短暂移动鼠标并向 Explorer 工具栏发送点击，期间请勿移动鼠标。

```powershell
cargo test --manifest-path tray/Cargo.toml --release --locked
cargo clippy --manifest-path tray/Cargo.toml --release --locked --all-targets -- -D warnings
python -u tray/test/check.py $PlugHelm target/release/tray.exe --explorer
```

2026-12-28，Windows 10 x64、Rust 1.101.0 GNU，使用未改动的管理器：验证动态发现、未启用不启动、重复启动、设置拒绝与热重载、分组持久化、三种点击回调、原本隐藏项不接管、正常停止、插件中断后无规则恢复、宿主中断和禁用。直接送达窗口、投递消息和 Explorer 工具栏触发的面板及菜单均已检查。未覆盖其他 Windows 版本、所有第三方应用的具体响应或完整资源预算。
