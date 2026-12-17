# Week 1（M0）技术学习笔记：Linux 串口、PTY、UDP 非阻塞 I/O 与 RAII 所有权

- **所属里程碑**：M0（最小可运行设备接入骨架，2026-12-15 ~ 2026-12-21）
- **核心学习目标**：理解并掌握嵌入式 Linux 应用层两类异构字符/数据报 I/O 的底层语义差异，以及 C++20 RAII 资源安全封装与跨架构 CMake 工程基础。

---

## 1. 学习定位（8 维对齐）

- **当前在学习什么技术**：Linux TTY/`termios`（`cfmakeraw`、`VMIN`/`VTIME`、`O_NOCTTY`/`O_CLOEXEC`）、POSIX PTY（`/dev/ptmx`）、UDP 非阻塞数据报语义（`MSG_TRUNC`、零长报文、源端点）、`UniqueFd` 独占所有权模型、CMake Target 导出与 ARM64 Toolchain 文件。
- **为什么学习该技术**：串口（IMU/Modbus）与 UDP（激光雷达/高速遥测）是移动机器人最常见的两类底层输入；如果把 TCP 字节流直觉直接套用到串口和 UDP 上，会在真实硬件和压测中引发“误判 EOF”“静默截断污染 CRC”“控制终端劫持”“fd 泄漏”等致命问题。
- **它在项目中的位置**：位于整个 RoboEdge 架构最底层（`Base` + `Transport` 层），直接向上支撑 M1 的协议解析与单 Reactor 调度，以及 M3 的解析前原始输入旁路录制。
- **需要掌握到什么程度**：**L2+（接近 L3 核心底座）**——不仅能调用 `termios`/`recvfrom` API，还要能说清内核 `n_tty` 行规程、`VMIN=0` 与 `O_NONBLOCK` 交互语义、USB 串口拆包、`MSG_TRUNC` 检测原理，以及移动语义在 `UniqueFd` 中的异常安全不变量。

---

## 2. 核心原理精讲（避坑清单）

### 2.1 Linux TTY 与 `termios`（串口不是 TCP）
1. **为什么必须 `cfmakeraw()`？**
   - Linux 内核默认把 TTY 当作交互式终端（规范模式 `ICANON`：按行缓冲、回显 `ECHO`、把 `` 改写成 `
`、遇到 `Ctrl+C` (`0x03`) 发 `SIGINT`、软件流控 `IXON` 吞掉 `0x11`/`0x13`）。
   - 传感器发送的是二进制字节流（任意字节 `0x00~0xFF` 均可能出现），不调 `cfmakeraw()` 会导致二进制帧被内核静默改写甚至杀掉进程！
2. **最经典的坑：`O_NONBLOCK` 下 `VMIN=0, VTIME=0` vs `VMIN=1, VTIME=0`**
   - 在 Linux `n_tty` 驱动中，若 `VMIN=0, VTIME=0`，即使设置了 `O_NONBLOCK`，缓冲区无数据时 `read()` 会返回 `0` 而不是 `-1`（`errno=EAGAIN`）！
   - 若套用 TCP 的 `read() == 0 => 对端关闭` 惯性，只要读空就会立刻误判串口断开（探索周 Day 6 已亲身实测）。
   - **正确做法**：`O_NONBLOCK` 配合 `c_cc[VMIN] = 1; c_cc[VTIME] = 0;`，此时无数据稳定返回 `-1` 且 `errno == EAGAIN`；只有当 `EPOLLHUP`/`EPOLLERR` 或 `EIO`/`ENODEV`（物理拔掉本端 USB 串口芯片）时才判定底层断开。
3. **`open()` 标志位铁律**：`O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC`
   - `O_NOCTTY`：防止该串口意外成为当前进程的控制终端（否则线路噪声或断线可能给守护进程发 `SIGHUP`）。
   - `O_CLOEXEC`：防止未来 `fork`/`exec` 子进程意外继承并占用串口 fd。
4. **物理串口 vs PTY 边界**：
   - PTY（`/dev/ptmx` → `grantpt` → `unlockpt` → `ptsname`）适合自动化单测和 CI；
   - 真实 CH340G 硬件会暴露 **32 B USB Full-Speed Bulk 端点自动拆包**、波特率失配乱码以及**拔对端线/断电本端收不到 `EPOLLHUP`**（只能靠 M1 的 `timerfd` 看门狗发现 `DataHealth::STALE`）。

### 2.2 UDP 非阻塞数据报（数据报不是字节流）
1. **单次 `recvfrom` 严格对应一个完整 UDP 数据报**：不存在 TCP/串口式的“半包粘包”；但相反，若用户传入的接收缓冲 `buf_len < datagram_len`，内核会**直接截断并丢弃该报文的剩余字节**（不会留给下一次 `recvfrom`！）。
2. **如何检测截断（`MSG_TRUNC`）？**
   - 普通 `recvfrom(..., 0)` 发生截断时仅返回 `buf_len`，调用方根本无从察觉！
   - Linux 下传入 `MSG_TRUNC` 标志调用 `recvfrom(fd, buf, buf_len, MSG_TRUNC, ...)`，返回值变为**内核收到的真实数据报长度**（即便超过 `buf_len`）。只要 `ret > static_cast<ssize_t>(buf_len)`，就能 100% 精准识别截断并返回 `IoStatus::Truncated`，绝不把被截断的脏包喂给协议解析层！
3. **零长度 UDP 数据报是合法的**：`recvfrom` 返回 `0` 不代表断连（UDP 无连接！），代表收到一个合法的 0 字节负载数据报。

### 2.3 `UniqueFd` 与零拷贝所有权思维
- POSIX `fd` 是稀缺内核句柄（默认 `ulimit -n` 有限），且在关闭后内核会**立刻按最小可用编号复用**该整数值。
- `UniqueFd` 必须满足：**禁止拷贝**（防止 double-close 误关新打开的无关 fd！）、**允许移动**（移动后源对象置为 `-1`）、`reset()` 妥善处理自重置（`if (fd_ == new_fd) return;`）、析构仅在 `fd_ >= 0` 时调用 `::close(fd_)`；同时支持 `release()` 显式交出所有权。

### 2.4 CMake 跨架构工程与本地 GoogleTest 源码
- 按 **ADR-020**，`roboedge_core` 仅依赖 C++20 STL + Linux POSIX，不链接任何第三方 `.so`，确保只需传入 `-DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake` 即可编出 ARM64 ELF。
- 测试层在交叉编译时不能链接宿主 `/usr/lib/x86_64-linux-gnu/libgtest.a`，而是直接通过 `add_subdirectory(/usr/src/googletest ...)` 用目标交叉编译器从本地源码构建 `GTest::gtest_main`，并在 `qemu-aarch64 -L /usr/aarch64-linux-gnu` 下直接跑通全套单测。

---

## 3. 官方文档优先阅读索引

- `man 3 termios`（重点看 Raw mode、`cfmakeraw`、`VMIN`/`VTIME`、`tcflush`、`tcsetattr` 返回值陷阱：部分成功也可能返回 0，需 `tcgetattr` 复核关键项或明确处理）
- `man 7 pty` & `man 3 posix_openpt`
- `man 2 recvfrom`（重点看 `MSG_TRUNC` 在 Linux UDP 上的语义与返回值）
- `man 2 open`（`O_NOCTTY`、`O_NONBLOCK`、`O_CLOEXEC`）

---

## 4. 值得进一步研究的问题

1. `tcsetattr(fd, TCSANOW, &tty)` 在 POSIX 规范中**只要有任意一项属性生效就会返回 `0`**——工程中如何通过紧接着 `tcgetattr()` 比对关键位（`c_cflag`/`c_lflag`/波特率）来防止静默配置失败？
2. `write()` 向非阻塞串口写数据时遇到短写（partial write）或内核发送缓冲满（`EAGAIN`）怎么处理？M1 的 Modbus RTU 轮询发包将如何结合 `EPOLLOUT` 或写缓冲处理？
3. 在 Linux 下，`close(fd)` 返回 `EINTR` 时**绝对不能重试 `close(fd)`**（Linux 内核此时已释放 fd，重试会误关多线程中新分配的同一 fd 编号）——`UniqueFd` 析构应如何处理 `::close()` 返回值？

---

## 5. 高频面试官追问（结合 M0 真实设计）

1. **为什么不直接把 `SerialTransport` 和 `UdpTransport` 抽象成同一个 `Read(span<byte>) -> ssize_t` 虚基类？**
   - 答题锚点：字节流短读 vs 数据报截断（`MSG_TRUNC`）、零长返回语义相反（串口异常/配置坑 vs UDP 合法空包）、UDP 需要对端来源地址；过早抹平语义会让上层把截断错当 CRC 错误并污染故障回放。
2. **你在 Linux 非阻塞串口上踩过最印象深刻的坑是什么？**
   - 答题锚点：`VMIN=0, VTIME=0` 配合 `O_NONBLOCK` 导致 `read()==0` 被误判为 EOF；以及真实 CH340G 32B USB 端点拆包、拔对端线无 `EPOLLHUP`。
3. **为什么 `UniqueFd` 的析构函数里 `close()` 返回 `EINTR` 不能循环重试？**
   - 答题锚点：Linux 内核保证 `close()` 在返回 `EINTR` 前已把 fd 从进程文件描述符表移除；多线程环境下此时另一线程可能已通过 `open`/`socket` 拿到相同 fd 数值，重试 `close` 会酿成灾难性跨线程关错 fd。
4. **如果在 ARM64 交叉编译环境里没有预装第三方 `.so`，你的核心库如何做到零痛点跨架构构建与测试？**
   - 答题锚点：ADR-020 架构分层（核心库零第三方强依赖 + `LogSink` 回调注入 + 测试层源码级接入本地 `googletest` + `qemu-aarch64` 用户态指令验证，并诚实界定 QEMU 与真实板端硬件外设联调的边界）。
