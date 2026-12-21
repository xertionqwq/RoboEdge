# RoboEdge 11 周开发与学习路线（PLAN）

- **总周期**：2026-12-15 至 2027-02-28（11 周，有效项目预算 160h，机动 30h）
- **日历风险提醒**：1 月上旬可能存在期末考试；**2027 年春节为 2 月 6 日**（撞档原 Week 8–9）。因此策略为：**严格执行功能分层裁剪，力争春节前（2 月 4 日前）跑通 M3 最小闭环并冻结新功能**，节后专注压测报告、ARM64/systemd 工程化交付与面试准备。
- **滚动评估规则**：每完成一个里程碑，结合实际剩余时间决定是否提前进入下一里程碑，或对已有模块做加固优化。
- **微切片与四步门禁原则（自 M1a 起生效）**：不再按整周创建单一大型 OpenSpec，每个子里程碑开工前拆为 **2~3 片微切片**确认（每片聚焦 1~2 个核心概念、核心生产代码约 150~400 行、独立可编译且可单测闭环）；每片严格走 **4 步门禁**（概念微课与取舍 → 一页纸极简微 OpenSpec 与三级滤网对齐 → 授权实现与多端验证 → 精读与 `docs/tech/` 收口），每片开工前按 `L1`（省力）/ `L2`（默认标准）/ `L3`（深度手写）三档点单。完整细则见 `AGENTS.md`。
- **硬约束分级验证与实验隔离原则**：`core/` 与 OpenSpec 永远一步落地正确方案，绝不先写错再返工；API/防御级小约束在主单测中用负例锁死；高价值/反直觉系统机制坑（每大里程碑精选 1~2 个或按需点菜）统一放入 `tools/experiments/`，受 `ROBOEDGE_BUILD_EXPERIMENTS=OFF` 隔离（不进 `roboedge_core`、不进默认 `ctest`、不写 OpenSpec），以 50~100 行单文件一键双跑 `BAD` vs `GOOD` 输出定量对比；M1c 起自然合流至 `tools/benchmark/`。

## 1. 功能分层边界

### 必须完成（核心护城河）
- 零 ROS2、零第三方强依赖的 `roboedge_core`（支持 CMake `find_package` 导出 + ARM64 交叉编译）
- `SerialTransport`（PTY + 双 CH340G，`O_NONBLOCK + VMIN=1, VTIME=0`）+ `UdpTransport`（保留数据报边界）
- `ModbusRtuProtocol`（仅 `0x03` 读寄存器 + 异常响应 `0x83` + CRC16 + 单事务状态机）+ `BinarySensorProtocol`
- 单 Reactor（`epoll LT + timerfd + eventfd` + 有限读预算）+ `DeviceSession` 双状态机 + 指数退避重连
- **差异化 A**：共享 FIFO 基线 vs 每流独立有界队列 + 分级输出线程 + 可配置过载策略 + 优雅停机 + T0–T4 打点
- **差异化 B（设备故障检测与恢复）**：连接/健康双状态机、UART/UDP 差异化错误语义、指数退避重连与单设备故障隔离；配套 **ROS 2 / DDS 通信深化**：`roboedge_ros`（独立 `ament_cmake` 包链接核心库）+ `Imu`/`Range`/`DiagnosticArray` + `tc netem` 弱网 QoS 与发布隔离实验
- **差异化 C**：旁路 `FaultRecorder`（含 `RX/TX/TIMEOUT/SESSION/FAULT` 记录、版本化显式字节序二进制格式 + CRC32 + 有界环形 pre-trigger 缓冲 + 故障触发异步 post-trigger 快照 + 丢包缺口与截断恢复）+ `roboedge-replay` 离线回放对账
- `roboedge-cli`（`AF_UNIX + SOCK_SEQPACKET` + JSON）、GTest、ASan/UBSan/TSan、基准报告、ARM64 QEMU 验证、`systemd` 模板

### 可以简化（保深度、控工时）
- Modbus RTU：仅做单主单从只读 `0x03`（可选复用 `0x04`），不做写功能码与多从站仲裁
- 配置：最小静态 YAML（无热重载）
- Recorder 存储：单次触发生成独立快照文件 + 目录总配额 FIFO 清理；单 Recorder 线程
- Replay：优先实现 **ASAP 全速确定性输入回放与错误计数对账**（原速/倍速/单步作为可选增强）
- ROS 诊断：直接发布 `diagnostic_msgs/msg/DiagnosticArray`（不强依赖 `diagnostic_updater`）
- ROS 录包：直接复用外部 `ros2 bag record`，不重复造 `rosbag2_cpp` 写入器

### 明确延期（仅 M3 提前冻结且有余力时按需选做）
- `SocketCAN / vcan`、`TcpTransport`、`ROS2 Lifecycle Node`、跨进程 SHM / Loaned Message、无锁 SPSC 队列、自定义内存池、Qt 界面、MCP 只读诊断工具、真实 ARM 开发板部署

## 2. 版本里程碑（M0 → M4）

### M0：最小可运行设备接入骨架（Week 1：2026.12.15–12.21，预算 14h）
- **学习重点**：Linux TTY/`termios`（`cfmakeraw`、`VMIN=1`、非阻塞语义）、PTY、UDP Socket、CMake 导出骨架、GoogleTest、ARM64 Toolchain 文件。
- **交付物**：最小 CMake 工程、`UniqueFd`、极简错误/时间戳与日志 Sink、`SerialTransport`、`UdpTransport`、极简 `roboedge-sim`、核心单测、ARM64 工具链配置。
- **硬验收**：
  1. 同时接收 PTY 与 UDP 两路模拟源；
  2. 单测验证 `VMIN=1` 读空返 `WouldBlock`（不误判 EOF）及 UDP 数据报边界保留；
  3. 双 CH340G 真串口收发跑通；
  4. `aarch64-linux-gnu-g++` 交叉编译核心自测并在 `qemu-aarch64` 通过。

### M1：独立 Linux 端侧设备网关闭环（Week 2–4：2026.12.22–2027.01.11，预算 44h）
- **M1a（Week 2，14h）**：`BinarySensorProtocol` + `ModbusRtuProtocol`（`0x03` + `0x83` + CRC16 + 事务超时）+ 增量拆帧/分片/粘包/坏帧/重同步自动化测试。
- **M1b（Week 3，14h）**：单 Reactor（`epoll LT + timerfd + eventfd` + 每轮读预算）+ `DeviceSession`（`ConnectionState × DataHealth`）+ 指数退避重连 + 防旧 fd 复用 + `AF_UNIX SOCK_SEQPACKET` 控制面与 `roboedge-cli`。
- **M1c（Week 4，16h）**：Data Pipeline（共享 FIFO 基线 vs 每流独立有界队列 + 分级输出 + 可配过载策略 + 优雅停机 + T0–T4 延迟指标）+ 最小静态 YAML 配置与 `roboedge-daemon`。
- **硬验收**：
  1. 单设备断连/停发/乱码时其余设备不受影响、无 `epoll` 空转；
  2. 慢消费者高压下，独立队列 + 分级输出相较共享 FIFO 可量化压低低延迟流 P99 并锁死内存；
  3. ASan + TSan 测试通过；`roboedge-daemon` 脱离 ROS 2 独立运行。

### M2：ROS 2 集成与 DDS 通信机制对照实验（Week 5–6：2027.01.12–01.25，预算 32h）
- **Week 5（16h）**：`roboedge_core` 安装导出 + `roboedge_ros`（`ament_cmake` + `find_package`）+ 标准消息（`Imu`/`Range`）与 `DiagnosticArray` 发布 + QoS 配置 + 严格有序停机。
- **Week 6（16h）**：DDS / RTPS 原理深化 + 自动化对照实验（`tc netem` 弱网 `Best Effort` vs `Reliable`、History Depth、不同负载大小、Reactor 直发 vs 独立输出线程、进程内通信路径对比）。
- **硬验收**：
  1. 设备输入 → `roboedge-ros` → ROS 2 Subscriber 端到端 T0–T5 延迟可测；
  2. 产出可复现的弱网/QoS 对照实验报告；
  3. `roboedge_core` 保持零 ROS 2 依赖。
  > **求职节点**：M2 完成后即可将已验证成果写入简历并试投日常实习。

### M3：故障快照与离线回放闭环（Week 7–8：2027.01.26–02.08，预算 32h，力争春节前冻结）
- **Week 7（16h）**：解析前旁路抓取（`RX/TX/TIMEOUT/SESSION/FAULT`）+ 有界 Recorder 队列 + 环形 pre-trigger 缓存 + 故障触发异步快照（含 post-trigger）+ 版本化显式字节序二进制格式与 CRC32。
- **Week 8（16h）**：`roboedge-replay` 快照读取与离线全速回放 + 故障解析计数对账 + 队列满/磁盘只读/配额满异常降级与不完整标注 + 截断快照文件恢复。
- **硬验收**：
  1. 注入 CRC 错误/超时故障 → 自动落盘前后原始数据与协议事件 → `roboedge-replay` 100% 复现解析错误计数；
  2. 队列打满/目录只读/磁盘配额耗尽下主业务不阻塞且显式标注不完整；
  3. 人为截断快照尾部可安全恢复至最后一条完整记录。
  > **功能冻结红线**：M3 完成后原则上冻结所有主要新功能。

### M4：系统压测、工程化交付与面试收口（Week 9–11：2027.02.09–02.28，预算 38h）
- **Week 9（16h）**：7 组控制变量性能实验（Reactor 预算、队列隔离、有界内存保护、DDS 发布隔离、同步 vs 异步记录、进程内 vs 普通路径、设备恢复耗时）+ 长时间稳态 RSS/CPU 观测 + ASan/UBSan/TSan 回归。
- **Week 10（12h）**：ARM64 完整交叉编译与 QEMU 用户态验证、`systemd` 服务单元模板、自动化测试脚本与完整文档（`README`、架构图、ADR）。
- **Week 11（10h）**：缺陷收尾、简历与代码/数据 100% 对账、整理 30s/2min/5min/15min/30min 面试讲解与核心源码深挖题库。
- **硬验收**：所有基准实验一键可复现、简历无未经核实的数据或能力宣称。
