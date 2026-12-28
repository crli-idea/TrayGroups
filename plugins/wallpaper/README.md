# 每屏壁纸

按需启动。wallpaper.list 列出显示器 ID、坐标、宽高、当前壁纸及匹配结果。wallpaper.preview 仅检查匹配和图片能否解码。wallpaper.apply 明确应用，先验证所有选中图片，后续显示器设置失败会尝试回滚。不会在启动、预演或重载时修改桌面。

monitors 是显示器 ID 到图片的映射，优先于 by_resolution 的宽x高映射；相对路径以插件目录为准。未匹配的屏幕保持原图。position 可省略，0 到 5 依次为居中、平铺、拉伸、适应、填充、跨屏。跨屏与独立壁纸冲突。默认使用随包提供的两张项目图片。

例如已启用并启动后，先查询 status 的 revision，再提交完整的分辨率表。以下以修订 1 为例：
```json
{"id":11,"op":"commit","plugin":"wallpaper","revision":1,"patch":{"by_resolution":{"1920x1080":"resources/wallpaper_4717x2984.jpg","3840x2160":"resources/wallpaper_4717x2984.jpg","1080x1920":"resources/wallpaper_2832x4256.jpg"}}}
{"id":12,"op":"call","command":"wallpaper.preview"}
{"id":13,"op":"call","command":"wallpaper.apply"}
```

## 独立构建和测试

在仓库根目录使用[已构建的 PlugHelm](../../README.md#构建与联调)（先设置 `$PlugHelm`）。下列 JSON 逐行输入，每次等返回再执行下一步。持续使用请改用持久化根目录。

```powershell
cargo build --release --locked --manifest-path plugins/wallpaper/Cargo.toml
cargo test --release --locked --manifest-path plugins/wallpaper/Cargo.toml
python test/services/check.py $PlugHelm wallpaper
$root = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
$pkg = New-Item -ItemType Directory -Path "$root\plugins\wallpaper" -Force
Copy-Item target/release/wallpaper.exe, plugins/wallpaper/plugin.yml -Destination $pkg.FullName
Copy-Item plugins/wallpaper/resources -Recurse -Destination $pkg.FullName
& $PlugHelm --root $root serve
```

```json
{"id":2,"op":"enable","plugin":"wallpaper","revision":0}
{"id":3,"op":"start","plugin":"wallpaper"}
{"id":4,"op":"call","command":"wallpaper.list"}
{"id":5,"op":"stop","plugin":"wallpaper"}
{"id":6,"op":"exit"}
```

[管理器集成测试](../../test/services/check.py) 无包名时覆盖三个插件及组合隔离。指定 --desktop 时用 Pillow 验证真实桌面 PNG；临时截图随测试目录清理。
