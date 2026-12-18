# QHive

基于 **Qt6 / C++17** 的跨平台 HTTP/HTTPS 下载工具，支持多任务并发、多线程分片、断点续传、任务持久化、全局并发控制以及分片完整性校验。

## ✨ 核心特性

- 🚀 **多任务并发** – 同时管理多个下载任务，任务之间互不阻塞。
- ⚡ **多线程分片** – 按文件大小动态切分 1~16 个分片并行下载（4MB~32MB/片）。
- 🔁 **断点续传** – 支持暂停/恢复，程序重启后自动恢复未完成任务。
- 🛡️ **智能降级** – 服务器不支持 `Accept-Ranges` 时自动回退单请求模式。
- 🔄 **失败重试** – 分片级指数退避重试（1s/2s/4s，最多 3 次），支持任务级重试。
- 🧩 **合并完整性校验** – 校验每个分片大小及最终文件总大小，定位损坏分片并支持仅重下坏分片。
- 💾 **任务持久化** – SQLite 存储任务状态、临时目录与分片 JSON，重启后自动恢复并校验临时文件。
- 🎯 **全局并发控制** – QSemaphore 限制全局并发请求数（默认 16），采用非阻塞 `tryAcquire` 避免阻塞 UI 线程。
- 🧵 **统一网络线程池** – 固定数量的 `NetworkContext`，每线程持有独立 `QNetworkAccessManager` 与事件循环。
- 📂 **网络/磁盘 IO 解耦** – 网络线程只负责接收，写盘由独立 `FileWriterPool` 按路径哈希固定线程执行。
- 🎨 **现代化 GUI** – 任务列表支持多选、批量暂停/恢复/删除，实时速度平滑显示与进度更新。
  
  ## 🛠️ 技术栈
  
  | 模块  | 技术                                                 |
  | --- | -------------------------------------------------- |
  | 语言  | C++17                                              |
  | 框架  | Qt6 (Core, Gui, Widgets, Network, Concurrent, Sql) |
  | 构建  | CMake 3.20+                                        |
  | 数据库 | SQLite (Qt SQL)                                    |
  | 并发  | QThread + moveToThread + 事件循环 + 线程池 + QSemaphore   |
  | 协议  | HTTP/1.1 (HEAD, GET, Range)                        |
  
  ## 📂 目录结构
  
  ```text
  src/
  ├── core/          # HttpClient, DownloadTask, DownloadTypes
  ├── network/       # NetworkRequest, HeadRequest, DownloadRequest
  │                  # NetworkContext, NetworkContextPool
  ├── utils/         # FileWriter, FileWriterPool, GlobalConcurrency
  ├── database/      # DatabaseManager, TaskRepository
  └── ui/            # QHive, DownloadDialog, DownloadTaskItemWidget
  ```

## 📦 依赖

- Qt 6.x（Core, Gui, Widgets, Network, Concurrent, Sql）

- CMake 3.20+

- C++17 编译器（MSVC 2019+ / GCC 9+ / Clang 10+）

## 🗺️ 后续规划

- 全局限速（令牌桶）

- SHA-256 / 哈希级完整性校验（当前已实现分片大小与总大小校验）

- 代理支持（HTTP / SOCKS5）

- 多源下载（镜像加速）

- 独立数据库写线程

- 合并过程中边读边删分片，降低峰值磁盘占用

## 📜 协议

[MIT License](https://opensource.org/licenses/MIT)

## 👤 作者

**YuanChengHui** – [GitHub](https://github.com/YuanChengHui) | yuanchenghui_dev@163.com

*如果这个项目对你有帮助，欢迎 Star ⭐ 支持！*