# Design: m0-transport-foundation

## Context

参见 `proposal.md` 与 `PROJECT_CONTEXT.md`、`docs/adr/README.md`（ADR-002、ADR-006、ADR-019、ADR-020）。
当前仓库位于 WSL2 Ubuntu 26.04.1 LTS 原生 `ext4`（`~/Code/RoboEdge`），工具链为 `g++ 15.2.0`、`cmake 4.2.3`、`ninja 1.13.2`、`aarch64-linux-gnu-g++ 15.2.0`（默认 sysroot 为 `/`）、`qemu-aarch64 10.2.1`，本机 `/usr/src/googletest`（1.17.0 源码）已就绪。

## Goals / Non-Goals

**Goals:**
- 建立方案 A 目录下的最小 CMake 工程与 `roboedge_core` 静态库（别名 `roboedge::core`），实现 `ROBOEDGE_BUILD_TESTS=OFF` 完全零外部依赖独立构建，以及 x86_64/ARM64 本地源码 GTest + `qemu-aarch64` 零联网验证。
- 精确定义 `UniqueFd`、`IoResult`/`IoStatus`、`monotonic_ns`、`LogSink`、`SerialTransport`、`UdpTransport`（零动态分配 `UdpEndpoint`）的公开接口与状态边界。
- 提供最小 `roboedge-sim`（PTY 双向握手发送 / UDP 发送 / 物理串口收发对账）与覆盖全契约的单元测试及进程内双路 `poll` 集成测试。

**Non-Goals:**
- 不实现 `epoll` Reactor、`timerfd`、`eventfd`（归属 M1b）。
- 不实现协议解析（Binary / Modbus RTU，归属 M1a）。
- 不抽取统一 `ITransport` 虚基类或动态工厂。
- 不引入 `spdlog`、`yaml-cpp`、`nlohmann/json` 或 ROS 2 依赖。

## Decisions

### 1. 目录组织（方案 A）

```text
RoboEdge/
├── CMakeLists.txt
├── cmake/
│   └── toolchains/
│       └── aarch64-linux-gnu.cmake
├── core/
│   ├── include/roboedge/
│   │   ├── base/
│   │   │   ├── unique_fd.hpp
│   │   │   ├── io_result.hpp
│   │   │   ├── time.hpp
│   │   │   └── log_sink.hpp
│   │   └── transport/
│   │       ├── serial_transport.hpp
│   │       └── udp_transport.hpp
│   └── src/
│       ├── base/
│       │   └── log_sink.cpp
│       └── transport/
│           ├── serial_transport.cpp
│           └── udp_transport.cpp
├── tools/
│   └── simulator/
│       └── main.cpp
└── tests/
    ├── unit/
    │   ├── unique_fd_test.cpp
    │   ├── serial_transport_test.cpp
    │   └── udp_transport_test.cpp
    └── integration/
        └── transport_integration_test.cpp
```

### 2. 独立强类型 Transport 与零分配 `UdpEndpoint`

- `SerialTransport`（`namespace roboedge`）：不可拷贝、可移动，独占一个 `UniqueFd`。
  - `IoResult open(const SerialConfig& config) noexcept;` / `void close() noexcept;`
  - `IoResult read(std::span<std::byte> buffer) noexcept;`
  - `IoResult write(std::span<const std::byte> data) noexcept;`
  - `bool is_open() const noexcept;` / `int native_handle() const noexcept;`
- `UdpTransport`：不可拷贝、可移动，独占一个 `UniqueFd`。
  - **零分配端点结构**：
    ```cpp
    struct UdpEndpoint {
      std::array<std::uint8_t, 4> ipv4{0, 0, 0, 0};  // 4 字节 IPv4（网络顺序各字节）
      std::uint16_t port{0};                          // 主机字节序端口
    };
    ```
    并提供初始化/展示边界的辅助函数 `parse_ipv4(std::string_view, std::array<std::uint8_t, 4>&)` 与 `format_ipv4(std::array<std::uint8_t, 4>)`。热路径 `recv()`/`send_to()` 绝不触碰 `std::string` 动态分配，确保 `noexcept` 下不存在 OOM 触发 `std::terminate` 的隐患。
  - `UdpRecvResult recv(std::span<std::byte> buffer) noexcept;`（包含 `IoStatus status`、`std::size_t bytes_copied`、`std::size_t datagram_size`、`int sys_errno`、`UdpEndpoint peer`）。
  - `IoResult send_to(std::span<const std::byte> data, const UdpEndpoint& peer) noexcept;`
  - `UdpEndpoint local_endpoint() const noexcept;` / `bool is_open() const noexcept;` / `int native_handle() const noexcept;`。

### 3. `IoStatus`、`errno` 映射与对象状态边界

```cpp
enum class IoStatus : std::uint8_t {
  Ok,
  WouldBlock,
  Interrupted,
  Disconnected,
  Truncated,
  InvalidArgument,
  Error,
};
```

- **统一状态边界（SerialTransport & UdpTransport）**：
  - 未打开或移动转移后的对象调用读写 → 返回 `InvalidArgument`，`sys_errno = 0`；
  - 已打开状态下重复调用 `open()` → 返回 `InvalidArgument`，`sys_errno = 0`（保持原连接不变，必须先 `close()`）；
  - 重复调用 `close()` → 安全无操作。
- **`SerialTransport` 细节（含 MF-1 / MF-2）**：
  - `open()`：校验波特率（`9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600`）与非空路径 → `::open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC)` 立刻由局部 `UniqueFd` 托管 → `tcgetattr` → `cfmakeraw` → 显式清 `IXOFF | IXANY`、`OPOST`、设 `CS8 | CREAD | CLOCAL`、清 `PARENB | CSTOPB | CRTSCTS`、设 `VMIN=1, VTIME=0`、设 `cfsetispeed`/`cfsetospeed` → `tcsetattr(fd, TCSANOW, &desired)` → **`tcgetattr` 按掩码回读校验**（仅比对 `cfgetispeed/ospeed == Bxxx`、上述 `c_cflag`/`c_iflag`/`c_oflag`/`c_lflag` 关键位以及 `VMIN==1 && VTIME==0`，**严禁**对整个 `termios` 结构体或完整 flags 字段做全等比较，以兼容 WSL2 6.18 `pty_set_termios()` 的合法规范化）。
  - `read()`：若 `buffer.empty()` 直接返回 `Ok(0)` 不发 syscall；否则 `::read`：`>0` → `Ok(n)`；`==0` → `Disconnected(sys_errno=0)`；`<0`：`EAGAIN/EWOULDBLOCK` → `WouldBlock`，`EINTR` → `Interrupted`，`EIO/ENODEV/ENXIO/EPIPE` → `Disconnected`，其余 → `Error`。
  - `write()`：若 `data.empty()` 直接返回 `Ok(0)` 不发 syscall；否则 `::write`：`>0` → `Ok(n)`；`==0` → `Error(sys_errno=0)`（防止上层无限重试）；`<0` 同上述映射。
- **`UdpTransport` 细节**：
  - `recv()`：即使 `buffer.empty()` 也传入非空哑字节指针与长度 `0` 执行 `::recvfrom(fd, ptr, buffer.size(), MSG_TRUNC, &src, &len)`：
    - `ret >= 0 && ret <= buffer.size()` → `Ok`（含 `0` 字节合法报文），`bytes_copied = ret`、`datagram_size = ret`；
    - `ret >= 0 && ret > buffer.size()` → `Truncated`，`bytes_copied = buffer.size()`、`datagram_size = ret`；
    - `ret < 0`：`EAGAIN/EWOULDBLOCK` → `WouldBlock`、`EINTR` → `Interrupted`、其余 → `Error`。

### 4. `UniqueFd`、`monotonic_ns` 与 `LogSink` 并发边界（MF-4）

- `UniqueFd`：禁拷贝、可移动（`noexcept` 并将源置 `-1`）、`reset()` 防自重置、`release()`、关闭时调用 `::close(fd_)` 后无条件置 `-1`（不对 `EINTR` 重试 `::close`）。
- `monotonic_ns()`：直接封装 `::clock_gettime(CLOCK_MONOTONIC, &ts)` 返回 `std::int64_t` 纳秒单调时间。
- `LogSink`：极简纯函数指针 `using LogCallback = void(*)(LogLevel, std::string_view tag, std::string_view msg, void* user_data) noexcept;`。并发契约锁定为：**在启动任何工作线程之前完成注册，运行期间不动态替换；所有可能打日志的工作线程退出并 `join` 之后再注销或销毁 `user_data`；回调自身必须线程安全、非阻塞、`noexcept`，消息视图仅同步调用期间有效。**由此无需在热路径加锁或拆分双原子。

### 5. PTY 双向握手与进程内集成测试（MF-5 & MF-7）

- **进程内双路集成测试（`transport_integration_test.cpp`）**：
  - 测试主线程先在进程内创建 PTY master/slave 并打开 `SerialTransport`（完成 `cfmakeraw` 与回读校验）与 `UdpTransport`（绑定 `127.0.0.1:0`）；
  - 确认接收端**已完全就绪**后，再由同进程内的发送线程向 PTY master 与 UDP 端口并发发送约定序号负载（正确处理短写与 `EAGAIN`），并等待主线程的 `poll` 循环收齐并逐字节对账全部数据后发信号（`std::promise`/`std::atomic`+超时），发送线程收到完成信号后再关闭 PTY master 退出。
  - **彻底解决两个问题**：① 零首包被行规程改写、零关闭 master 冲掉尾包的竞态；② `qemu-aarch64` 下无 ARM64 子进程 `Exec format error` 风险。
- **`roboedge-sim` 独立工具**：
  - 支持 `--mode pty`（打印并 flush 从端路径 → 读 stdin 等待 `READY` → 发送有限条数据 → 读 stdin 等待 `ACK` 或超时后关 master 退出；同时提供 `--no-handshake` 便捷手动调试模式）、`--mode udp`、`--mode serial-send`、`--mode serial-recv`（双 CH340G 实机对账入口）。
  - 独立 CLI 冒烟测试直接在宿主（或 ARM64 下显式 `qemu-aarch64 -L /usr/aarch64-linux-gnu ./roboedge-sim ...`）验证。

### 6. CMake 跨架构构建与 GoogleTest 解耦（MF-6 & Should-Clarify）

- `CMakeLists.txt`：
  - `project(RoboEdge LANGUAGES C CXX)`（支持内嵌本地 GoogleTest 源码需要的 C/CXX 语言）。
  - `option(ROBOEDGE_BUILD_TESTS "Build RoboEdge unit and integration tests" ON)`。
  - 仅当 `ROBOEDGE_BUILD_TESTS` 为 `ON` 时才执行测试依赖发现：若交叉编译或显式要求源码构建，则关闭 `BUILD_GMOCK`/`INSTALL_GTEST` 并 `add_subdirectory("${ROBOEDGE_GTEST_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_deps/googletest" EXCLUDE_FROM_ALL)`，避免误链接宿主机 x86_64 预编译 GTest；所有测试目标显式链接 `Threads::Threads`，用目标形式 `add_test(NAME ... COMMAND <target>)` 并配置 `TIMEOUT 15`。
  - 仅对项目自研 target 施加 `target_compile_options(... PRIVATE -Wall -Wextra -Wpedantic)`。
- `cmake/toolchains/aarch64-linux-gnu.cmake`：
  - 设 `CMAKE_SYSTEM_NAME Linux`、`CMAKE_SYSTEM_PROCESSOR aarch64`、`CMAKE_C_COMPILER aarch64-linux-gnu-gcc`、`CMAKE_CXX_COMPILER aarch64-linux-gnu-g++`；
  - 设 `CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu`、`CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER`、`CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY`、`CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY`、`CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY`（不强设 `CMAKE_SYSROOT`）；
  - 设 `CMAKE_CROSSCOMPILING_EMULATOR "qemu-aarch64;-L;/usr/aarch64-linux-gnu"`。

## Risks / Trade-offs

- **[Risk] `qemu-aarch64` 用户态仿真下 PTY ioctl（`grantpt`/`unlockpt`/`tcsetattr`）行为需动态实测确认** → **Mitigation**：任务 6.1 必须在真实 `qemu-aarch64` 上实际跑通包含 `serial_transport_test` 与 `transport_integration_test` 的全套 CTest，若发现 QEMU 特异行为如实定位记录。
- **[Risk] 双 CH340G 当前未插入电脑** → **Mitigation**：任务 6.3 独立成项并提供 `roboedge-sim --mode serial-send / serial-recv` 现成验收入口，硬件未接入前如实保持未勾选状态。
- **[Risk] `LogSink` 运行期不可动态替换限制了未来热切换日志接收器** → **Mitigation**：M0/M1/M2 启动初始化阶段一次性绑定 `spdlog` Sink 即完全满足需求，避免在无并发替换场景下过度设计锁或 RCU。
