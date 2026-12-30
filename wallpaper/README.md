# 显示器：壁纸和方向

Windows x64 的原生常驻插件，复用 PlugHelm 的 dialog-layout、serde_yaml_ng 和 windows-sys，保存时使用 yaml-edit（关闭默认功能，仅额外引入纯 Rust 语法树依赖），因为 serde_yaml_ng 重新序列化会丢弃行内注释与原有顺序。仅在编辑时构建语法树，写入前用类型化配置复核，不增加常驻服务。用 Windows 自带的 IDesktopWallpaper 读取设备和应用图片，GDI+ 在校验或制作缩略图时短暂解码文件。系统文件选择器、识别标记、预览只在用户请求时使用。无需改动 Core、协议或其他插件。

## 使用

双击 PlugHelm 左侧的「显示器」。下拉框列出在线屏及 Windows 仍能提供有效标识、原生尺寸的离线屏。编号只用于「识别屏幕」，以硬件标识保存名称、壁纸和方向。选择一台屏幕编辑后可继续切换，关闭窗口放弃未保存的草稿。

- 「选择图片」或「使用当前壁纸」只修改草稿。「取消指定」让此屏维持现有壁纸，不删除原图或已归档的图片。
- 「保存」复制所选图片、更新本插件的 config.yml，不切换桌面。离线设备可预先保存。点击「保存并应用」或托盘的「重新应用显示器配置」只对在线屏执行。应用前校验图片、设备和驱动，失败时尝试恢复；已保存的配置可重试。
- 「插件启动时应用」默认关闭。开启后在下次插件启动时尝试一次，未匹配的屏幕不接管；接入新屏不会自动触发。壁纸布局是 Windows 全局设置，仅在有匹配的壁纸时调整。

## 设备和文件

每个 monitors 节点的键为型号代码和 EDID 序列号。序列号不可用或在线屏重复时，改用 Windows 设备路径，换接口后可能需要重选。name 可以改名，不参与匹配。分辨率只作展示，不作匹配。以下为示例：

~~~yaml
defaults:
  wallpaper_mode: keep   # keep / center / tile / stretch / fit / fill
  apply_on_startup: false
monitors:
  "ABC1234:EXAMPLE":
    name: 左侧竖屏
    wallpaper: resources/wallpaper_2832x4256.jpg
    rotation: 90        # 从原生方向逆时针转 0、90、180、270 度
~~~

省略 wallpaper 或 rotation（或填 null）表示该项保持原样。新配置不使用顶层 rotation、by_resolution 和 position。旧配置应先备份，再把每个设备的路径与角度合并到同一节点。未知字段和未编辑的注释保留；保存时检查磁盘内容是否已被修改。

图片可选 JPG、PNG 和 BMP。保存外部文件时，按实际尺寸命名并复制到与 config.yml 同级的 resources/，引用使用相对路径。内容一致复用原文件，同名不同内容追加序号。个人图片不放入可替换的 app/，换电脑时一起复制 config.yml 和 resources/。源码中的 resources/ 为样例图片，不会自动分配给新屏幕。

## 构建和验证

Windows x64，使用 Rust 和资源编译器。构建只需要本仓库。把 plugin.yml、wallpaper.dll 和 resources/ 放在独立插件的 app/ 下。下列测试指定已构建的独立平台目录（含 plughelm.exe、plughelm-runtime.exe），使用 Python、PyYAML 和临时目录。测试从管理器启动插件、检查识别标记和真实对话框，最后结束临时会话；不切换实际方向或更换用户壁纸。

~~~powershell
cargo build --release --locked --manifest-path wallpaper/Cargo.toml
cargo test --release --locked --manifest-path wallpaper/Cargo.toml
cargo clippy --release --locked --all-targets --manifest-path wallpaper/Cargo.toml -- -D warnings
python -B wallpaper/test/check.py $PlugHelmDir $WallpaperDll
~~~

真实多屏验收需要在扩展桌面上切换两屏图片、保存方向、重新接线后再应用，观察是否按硬件匹配，并恢复测试前布局。模拟失败回滚及驱动预检不能替代真实多屏验收。
