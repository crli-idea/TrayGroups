# TrayGroups · v1.2.1 · Windows x64

本版发布五个独立的 PlugHelm v1.0 process 插件 ZIP。每个 ZIP 自带唯一的 plugin.yml、Windows x64 入口程序和必要的只读资源。

插件通过公开 JSONL 协议启动、调用和停止。标准输出只写协议响应，调试日志写标准错误或插件自己的数据目录。

每个 ZIP 的完整 SHA-256 由发布脚本在关闭 ZIP 后计算，并由发行检查脚本复核。

新增 `lockfinder`，使用 Windows Restart Manager 识别目标目录或文件的占用进程。
