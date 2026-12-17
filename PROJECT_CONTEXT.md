# RoboEdge 项目上下文（PROJECT_CONTEXT）

> **一句话定位**：面向移动机器人的端侧传感器接入与故障追溯系统（Robot Edge Sensor Gateway & Fault Recorder），以 **设备接入网关** 为主体，以 **原始输入故障快照与离线回放** 为特色，以 **异构数据流资源隔离、并发调度与 ROS 2 / DDS 通信性能** 为技术深度。

## 1. 个人背景与职业目标

- **背景**：重庆邮电大学计算机科学与技术 2028 届本科生（2026-12-14 立项）；距 2027 年 3 月暑期实习窗口约 11 周，距 28 届秋招约 8–9 个月；无正式企业实习与机器人实验室真机，2027 年课少可连续长期实习，全国可投。
- **确定职业主线（路线 A，探索周已拍板冻结）**：
  - **主投保底**：Linux 嵌入式应用层 C++ 系统软件（端侧守护、协议、并发、排障）。
  - **专业差异化**：ROS 2 / DDS 通信中间件（调度、QoS、尾延迟、弱网容错）。
  - **横向/辅助**：Qt 按需辅助展示；Agent 工程（MCP / Harness / Evals）按需做只读诊断加分；**不卷** MCU / RTOS / BSP 驱动 / SLAM / 运控算法。
- **已有底座与探索周沉淀**：
  - 既有仓库：`Netlib`（muduo 风格 epoll Reactor）、`TinyKV`（LSM-Tree 轻量存储）——本项目冻结旧仓库扩充，**禁止未经审查直接复制旧代码**，涉及简历必须以仓库实测为准。
  - 探索周仓库：`seven-expiration`（2026.12.08–12.14），已验证的关键工程事实直接服务于 RoboEdge：
    - Day 3：ROS 2 `KeepLast(100)` 慢消费 4 秒泄洪；`MultiThreadedExecutor` + 独立 `CallbackGroup` 将快流尾延迟压低 100×。
    - Day 5：有界队列背压省下 334 MiB RSS；下游异常通过队列关闭在 0.3 ms 内逆向级联解套零死锁。
    - Day 6：Linux TTY `n_tty` 在 `VMIN=0, VTIME=0` 下读空返 `0`（必须 `O_NONBLOCK + VMIN=1, VTIME=0`）；双 CH340G 真串口 32 B USB 端点自动拆包、波特率失配、拔对端线/USB 无 `EPOLLHUP` 必须靠 `timerfd` 看门狗兜底。
    - Day 7：进程内零拷贝（`unique_ptr`）降延迟 145×；`netns/veth/tc netem` 20% 真实 UDP 丢包下 `Reliable` 队头阻塞放大 160×。

## 2. 三个核心差异化方向

1. **差异化 A — 异构数据流资源隔离与过载控制**：共享 FIFO 基线 vs 每流独立有界队列、内存配额、低延迟流与高带宽流分级输出、I/O 线程永不因下游队满阻塞、可配置过载策略。
2. **差异化 B — 异构设备故障检测与恢复**：连接状态（`CLOSED/OPENING/ACTIVE/BACKOFF`）与数据健康状态（`UNKNOWN/HEALTHY/DEGRADED/STALE`）分离；保留 UART/UDP 各自 I/O 错误语义；单主单从 Modbus RTU 事务状态机（按预期响应长度 + CRC16 + `timerfd` 超时，不依赖不可靠的用户态 `t3.5` 静默）；指数退避重连与旧 fd 防串扰。
3. **差异化 C — 原始输入故障快照与离线回放**：解析前旁路记录（含 `RX_RAW`、`TX_RAW`、`TIMEOUT_EVENT`、`SESSION_STATE`、`FAULT_TRIGGER`）、有界循环 pre-trigger 缓存、故障触发异步快照（含 post-trigger）、版本化显式字节序二进制格式 + CRC32、丢包缺口标注、截断恢复与离线全速回放对账。

## 3. 已确认环境基线与核心硬决策

- **开发环境**：Windows 11 + WSL2 Ubuntu 26.04.1 LTS（内核 `6.18.40-WSL2`，16 核 / 19 GiB RAM，`systemd` PID 1）；`g++ 15.2.0`、`clang++ 21.1.8`、`cmake 4.2.3`、`ninja 1.13.2`、`aarch64-linux-gnu-g++ 15.2.0`、`qemu-aarch64 10.2.1`、`ROS 2 Lyrical Luth`（`rclcpp 32.0.4`, `rmw_fastrtps_cpp 9.4.11`）、`googletest 1.17.0`、`spdlog 1.15.3`、`yaml-cpp 0.8.0`、`openspec 2.2.0`；双 CH340G 通过 Windows `usbipd` 透传（WSL2 内核已含 `ch341`、`netem`、`vcan` 模块）。
- **已拍板关键决策**：
  - **决策 1A（ADR-019）**：主代码仓库位于 WSL2 原生 `ext4`（`~/Code/RoboEdge`），规避 Windows 9p 慢 I/O、空格路径对 `colcon`/`ament_cmake` 的破坏以及 UDS 限制；Windows 侧工作区仅用于后续 Git 推送同步。
  - **决策 2A（ADR-020）**：`roboedge_core` 零第三方库强依赖（仅依赖 C++20 标准库 + Linux POSIX，日志通过极简 Sink 回调注入）；`spdlog`、`yaml-cpp`、`nlohmann/json` 限制在 `apps/` 边界层，确保 `roboedge_core` 从 Week 1 起即可零折腾交叉编译为 ARM64 ELF 并在 QEMU 验证。
- **架构与真实性红线**：
  - 核心库严格零 ROS 2 依赖；`roboedge_ros` 通过 CMake `find_package(roboedge_core)` 链接，绝不复制核心代码。
  - 绝不宣称未实现功能、不编造性能数据、不将进程内通信说成跨进程零拷贝、不将 QEMU 用户态验证等同于真板部署、不将离线输入回放宣称为多线程确定性重放。
  - **明确不做**：自研完整 DDS、SLAM/Nav2/运控、MCU/RTOS/内核驱动、完整 CANopen、微服务、大型 Qt 平台、Agent 控制真实硬件。
