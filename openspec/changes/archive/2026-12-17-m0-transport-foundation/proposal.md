# Proposal: m0-transport-foundation

## Why

RoboEdge 需要为移动机器人端侧传感器接入建立稳定、可移植且语义清晰的 Linux Native 底层基座（M0 里程碑）。串口字节流（UART/PTY）与 UDP 数据报在非阻塞空读、截断检测和断连通知上的内核语义完全不同，必须在引入协议解析、Reactor 和故障录制之前，把文件描述符所有权、非阻塞 I/O 结果语义以及 x86_64/ARM64 零外部强依赖构建契约一次性定准，避免后续里程碑大面积返工。

## What Changes

- 建立符合方案 A 的最小 CMake 工程与 `roboedge_core` 核心库骨架（严格零 ROS 2 依赖、零第三方 `.so` 强依赖，仅依赖 C++20 STL + Linux POSIX），预留后续 `find_package` 导出边界。
- 引入核心基础原语：`UniqueFd`（禁拷贝、可移动的 RAII 文件描述符所有权）、`IoResult` / `IoStatus`（保留原始 `errno` 的统一非阻塞 I/O 结果模型）、`monotonic_ns` 单调时钟工具及无第三方依赖的 `LogSink` 日志回调。
- 实现 `SerialTransport`（基于 Linux `termios` 原始模式、`O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC`、`VMIN=1, VTIME=0` 与 `tcgetattr` 关键位校验，兼容 PTY 与物理 CH340G 串口）与 `UdpTransport`（IPv4 非阻塞数据报套接字，支持 `:0` 临时端口、`MSG_TRUNC` 截断检测、0 字节合法报文及对端来源端点）。
- 不强行抽取统一 Transport 虚基类，显式保留字节流与数据报的差异化语义。
- 实现最小 `roboedge-sim` 模拟数据源工具（支持 PTY 与 UDP 模拟发送），配套 GoogleTest 单元与双路 `poll` 并发接收集成测试，以及 `aarch64-linux-gnu` 交叉编译（基于本机 `/usr/src/googletest` 源码）与 `qemu-aarch64` 验证闭环；双 CH340G 物理环回验收独立执行并记账。
- **范围外（明确不做）**：暂不实现正式 `epoll` Reactor、协议解析器（Binary/Modbus RTU）、`DeviceSession` 状态机、YAML 配置解析、UDS 控制面、有界流水线、ROS 2 适配与 Fault Recorder。

## Capabilities

### New Capabilities

- `core-primitives`: 提供 `UniqueFd` 独占生命周期管理、非阻塞 `IoResult` 语义模型、单调时钟与无外部依赖的 `LogSink` 回调契约。
- `serial-transport`: 提供 Linux 非阻塞原始串口设备打开、配置校验、读写及错误/断连语义映射，兼容 PTY 与物理串口设备。
- `udp-transport`: 提供 Linux 非阻塞 IPv4 UDP 套接字绑定、单数据报收发、`MSG_TRUNC` 截断检测、零长度报文处理与来源端点保留。
- `transport-simulator`: 提供面向开发与集成验证的最小 PTY 与 IPv4 UDP 模拟数据源（`roboedge-sim`）。
- `cross-arch-build`: 定义方案 A 目录下的 CMake 构建、零告警编译、`roboedge_core` 零第三方库依赖边界、x86_64/ARM64 本地源码 GTest 验证及物理串口独立验收契约。

### Modified Capabilities

<!-- 绿地项目，当前无已有能力规格被修改 -->

## Impact

- **新增代码与构建文件（应用阶段落地，规划阶段不创建）**：`CMakeLists.txt`、`cmake/toolchains/aarch64-linux-gnu.cmake`、`core/include/roboedge/{base,transport}/*`、`core/src/{base,transport}/*`、`tools/simulator/*`、`tests/{unit,integration}/*`。
- **依赖边界**：严格落实 ADR-002 与 ADR-020；`roboedge_core` 仅依赖 C++20 STL 与 Linux POSIX；GoogleTest 仅用于测试目标，ARM64 交叉编译直接编入本机 `/usr/src/googletest` 源码，不修改系统 apt 源。
- **后续衔接**：为 M1a（协议解析）、M1b（`epoll` Reactor 与 `DeviceSession`）及 M3（解析前原始输入录制）提供无歧义的 fd 所有权与 I/O 结果语义接口。
