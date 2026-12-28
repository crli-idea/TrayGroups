# 定时截图

常驻，默认每 10 分钟按本地零点对齐，1–1440 分钟可调。锁屏或会话不可用时跳过，不补拍。只写本地 PNG；多屏按 Windows 虚拟桌面摆放合成一张，屏幕之间的缺口留黑。流式处理 32 行像素，按天建目录，同名依次加 _2、_3。相对目录以管理器的数据根为准。

设置字段为 interval_minutes、output_directory 和 file_name_format。默认 Captures/yyyy-MM-dd/HH-mm.png。支持 y、M、d、H、h、m、s、f 和引号内的固定文本。示例见 [清单](plugin.yml)。

capture.status 查询下一次和本次进程最近结果，capture.now 手动保存一次，capture.pause、capture.resume 暂停和恢复定时任务。暂停期间仍可手动截图。

## 独立构建和测试

在仓库根目录使用[已构建的 PlugHelm](../README.md#构建与联调)（先设置 `$PlugHelm`）。下列 JSON 逐行输入，每次等返回再执行下一步。持续使用请改用持久化根目录。

```powershell
cargo build --release --locked --manifest-path capture/Cargo.toml
cargo test --release --locked --manifest-path capture/Cargo.toml
python integration/check.py $PlugHelm capture
$root = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
$pkg = New-Item -ItemType Directory -Path "$root\plugins\capture" -Force
Copy-Item target/release/capture.exe, capture/plugin.yml -Destination $pkg.FullName
& $PlugHelm --root $root serve
```

```json
{"id":2,"op":"enable","plugin":"capture","revision":0}
{"id":3,"op":"start","plugin":"capture"}
{"id":4,"op":"call","command":"capture.status"}
{"id":5,"op":"stop","plugin":"capture"}
{"id":6,"op":"exit"}
```

[本插件测试](test/check.py) 由[共享入口](../integration/check.py) 执行。验证本地时间对齐、锁屏跳过、同名文件不覆盖与多屏布局。给集成测试加 `--desktop` 可用 Pillow 解码真实桌面 PNG，临时图片随测试目录清理。使用 peer 处理握手与消息，png 流式编码避免保存整屏像素。
