# 组管理公共代码

group-kit 只在插件仓库使用：加载 collection.yml、解析树、生成 CLI 和 GUI 共用的操作、以当前进程的授权连接本机管理器。组结构不进入管理器或 libs/ui。协议由 PlugHelm 的 docs/collections.md 定义。默认不启用 GUI，native 仅用于独立更新窗口。command 共用命令解析，ops 共用更新设置校验与事务，control 单独链接 GPUI。管理器、控制、命令行、托盘和更新器都不必链接彼此的可执行文件。

cargo test --manifest-path kit/Cargo.toml --release --locked
