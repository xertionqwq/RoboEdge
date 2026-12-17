# Tasks: m0-transport-foundation

## 1. 工程骨架与跨架构 CMake 配置

- [x] 1.1 建立方案 A 顶层 `CMakeLists.txt`（声明 `roboedge_core` 与别名 `roboedge::core`、C++20、仅对自研目标施加 `-Wall -Wextra -Wpedantic`、`ROBOEDGE_BUILD_TESTS=OFF` 时完全跳过 GTest、`ON` 时原生/交叉编译均支持本地 `/usr/src/googletest` 源码构建且关 `BUILD_GMOCK`/`INSTALL_GTEST` 并链接 `Threads::Threads`、目标形式 `add_test` 设超时）及 `cmake/toolchains/aarch64-linux-gnu.cmake`（C/CXX 交叉编译器、`CMAKE_FIND_ROOT_PATH=/usr/aarch64-linux-gnu`、`PROGRAM=NEVER`、其余 `ONLY`、不强设 `CMAKE_SYSROOT`、设 `qemu-aarch64` emulator）；验证 x86_64 与 ARM64 在 `ROBOEDGE_BUILD_TESTS=OFF/ON` 下均零告警配置成功。

## 2. Core Primitives 基础原语与单元测试

- [x] 2.1 实现 `core/include/roboedge/base/unique_fd.hpp`、`io_result.hpp`、`time.hpp`、`log_sink.hpp` 与 `core/src/base/log_sink.cpp`（`UniqueFd` 禁拷贝可移动/自重置/`close EINTR` 不重试、`IoStatus` 统一 `sys_errno` 规范、`CLOCK_MONOTONIC` 纳秒时间、`LogSink` 并发注册生命周期契约）；同步编写 `tests/unit/unique_fd_test.cpp` 覆盖所有原语与边界条件，验证 x86_64 零告警编译且 `unique_fd_test` 全绿。

## 3. SerialTransport 非阻塞原始串口与单元测试

- [x] 3.1 实现 `core/include/roboedge/transport/serial_transport.hpp` 与 `core/src/transport/serial_transport.cpp`（`O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC`、`cfmakeraw` + 清 `IXOFF/IXANY/OPOST` + 8N1 无流控 + `VMIN=1, VTIME=0`、`tcgetattr` 按掩码回读校验、空 buffer 返 `Ok(0)`、非空 `read()==0` 返 `Disconnected(0)`、非空 `write()==0` 返 `Error`、`EIO/ENODEV/ENXIO/EPIPE` 归一化 `Disconnected`、未打开/重复 `open()` 返 `InvalidArgument(0)`、重复 `close()` 无操作）。
- [x] 3.2 编写 `tests/unit/serial_transport_test.cpp`（使用 POSIX PTY 验证合法打开与按掩码配置、非法路径/非 TTY/重复 `open()` 失败无泄漏、未打开/移动后读写返 `InvalidArgument(0)`、空 buffer 读写返 `Ok(0)`、对端打开无数据读空返 `WouldBlock`、`0x00/0x03/0x0D/0x0A/0x11/0x13/0xFF` 逐字节透传、对端关闭归一化为 `Disconnected`），验证编译零告警且 `serial_transport_test` 全绿。

## 4. UdpTransport 非阻塞数据报与单元测试

- [x] 4.1 实现 `core/include/roboedge/transport/udp_transport.hpp` 与 `core/src/transport/udp_transport.cpp`（定长 4 字节 IPv4 + 主机字节序 `uint16_t` 零分配 `UdpEndpoint` 与边界 parse/format 辅助、`SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC` 绑定含 `:0` 临时端口、`recvfrom(..., MSG_TRUNC)` 覆盖非空与空 buffer 场景、0 字节合法报文返 `Ok(0)`、超长返 `Truncated` 含真实报长与 peer、对象状态边界）。
- [x] 4.2 编写 `tests/unit/udp_transport_test.cpp`（覆盖 `:0` 绑定与非法地址/端口占用/重复 `open()` 无泄漏、未打开/移动后操作返 `InvalidArgument(0)`、3 条不同长度报文逐条独立交付与排空返 `WouldBlock`、非空及空 buffer 收 0 字节合法报文返 `Ok(0)`、32 B 短缓冲收 128 B 与空 buffer 收 16 B 均返 `Truncated` 且报出真实长度与消费单包、定点非空/空发送），验证编译零告警且 `udp_transport_test` 全绿。

## 5. 模拟工具与进程内双路并发集成测试

- [x] 5.1 实现最小命令行工具 `tools/simulator/main.cpp`（目标 `roboedge-sim`，支持 `--mode pty` 打印并 flush 从端路径且支持 `READY`/`ACK` 双向握手与超时清理、`--mode udp` 发送、`--mode serial-send` 与 `--mode serial-recv` 物理串口收发对账）；验证 `roboedge-sim --help` 及 PTY/UDP 独立 CLI 冒烟退出码 `0`。
- [x] 5.2 编写 `tests/integration/transport_integration_test.cpp`（采用进程内模拟发端 + 明确就绪/收齐双向同步信号，在有界超时内用简单 `poll` 循环同时接收 PTY 与 UDP 并发数据并逐字节对账，禁止固定 sleep），验证 x86_64 下 `ctest --output-on-failure` 全套测试全绿。

## 6. 跨架构 ARM64 验证、代码审校与物理串口独立验收

- [x] 6.1 使用 `cmake/toolchains/aarch64-linux-gnu.cmake` 分别验证 `ROBOEDGE_BUILD_TESTS=OFF` 独立编出 `roboedge_core`（核查归档与链接依赖）与 `ON` 编出全部目标及本地源码 GTest；执行 `file`/`readelf -d` 核验 `ELF 64-bit LSB ... ARM aarch64` 与零第三方 `.so` 依赖；通过 `ctest --output-on-failure`（`qemu-aarch64`）跑通全部单元测试与进程内双路集成测试，并显式经 `qemu-aarch64 -L /usr/aarch64-linux-gnu` 完成 `roboedge-sim` 独立 CLI 冒烟。
- [x] 6.2 完成独立 Code Review、中文注释优化与 x86_64 ASan/UBSan 全量回归验证，更新 `PROGRESS.md` 记录真实命令与结果。
- [x] 6.3 【独立硬件验收】接入双 CH340G 通过 `usbipd` 挂载至 WSL2（如 `/dev/ttyUSB0` ↔ `/dev/ttyUSB1`），使用 `roboedge-sim --mode serial-send` 与 `--mode serial-recv` 完成真实物理串口双向原始字节收发逐字节对账，单独记录实测现象与结果（严禁用 PTY 替代）。

## Workflow follow-up

- M0 全部软件、跨架构与双 CH340G 硬件验收完成后，使用 `openspec archive` 归档 `m0-transport-foundation` 并将增量规格同步到 `openspec/specs/`。
- 提交阶段性 Git commit 并推送至远端，供 Windows 侧工作区同步。
