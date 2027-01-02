# Wallpaper

`wallpaper` 是 PlugHelm v1.0 Windows x64 process 插件。

它通过 JSONL 动作提供显示器设置、识别和重新应用。插件自己拥有 COM、显示器、图片导入、旋转事务、窗口和文件选择器生命周期。

```powershell
cargo test --locked --manifest-path wallpaper/Cargo.toml
cargo build --release --locked --manifest-path wallpaper/Cargo.toml
```
