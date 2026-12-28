# ph

Windows 和 Linux 上的一次性本地管理客户端。二进制位于运行目录 plugins/cli/ 下；Linux 使用 plugin.linux.yml 部署为 plugin.yml。直接运行 ph help 查看语法；托盘菜单可打开交互控制台，输入 quit 退出。作为受管插件提供 cli.help、cli.open。

```powershell
cargo build --release --locked --manifest-path cli/Cargo.toml
python cli/test/check.py $PlugHelm target/release
ph tree
ph group create traygroups/desktop/work 工作
ph group assign capture traygroups/desktop/work
ph group enable traygroups/desktop/work --dry-run
ph group enable traygroups/desktop/work --yes
ph start capture
ph config set capture interval_minutes 10
ph group auto traygroups/desktop off --yes
ph stop capture
ph call update update.list --json
```

写入使用读取时的修订，不自动重放。异步安装与更新返回 queued 表示接收，最终结果查 update.list 和 update.history。 --json 输出结构化结果；拒绝或部分失败返回非零。命令行参数涉及空格时由外部 shell 引号传参。

交互模式可用单引号或双引号包围带空格的参数，反斜杠照原样保留。内嵌命令行和独立客户端共用命令语法，分别使用自身的本地入口授权。
