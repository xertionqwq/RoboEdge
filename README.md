# RoboEdge

**Robot Edge Sensor Gateway & Fault Recorder** —— 面向移动机器人的端侧传感器接入与故障追溯系统（Linux Native C++20 + ROS 2 独立适配）。

> **当前项目状态**：**已完成 M0 里程碑（2026-12-17）**。已落地零外部强依赖的 `roboedge_core`（`Base` + `SerialTransport` + `UdpTransport`）、`roboedge-sim` 模拟器与双 CH340G WSL2 穿透工具；通过 x86_64、ARM64 + QEMU 用户态（4/4 测试集、27/27 用例）、ASan/UBSan 以及双 CH340G 真实物理串口双向 600/600 B 零误码实测。M1–M4 模块尚待按计划开发。

## 项目定位

RoboEdge 运行于 Linux 端侧主控计算机，处于底层设备驱动与上层 ROS 2 应用之间，聚焦三个核心系统工程问题：

1. **异构数据流资源隔离与过载控制**：共享 FIFO 基线 vs 每流独立有界队列、分级输出与可配置过载策略，防止高带宽流/慢消费者拖垮关键低延迟数据流。
2. **异构设备故障检测与恢复**：保留 UART / UDP 各自 I/O 语义，分离连接状态与数据健康状态，通过事务超时、重同步与指数退避重连实现单设备故障隔离。
3. **原始输入故障快照与离线回放**：解析前旁路记录原始字节与关键协议事件，以有界循环缓存维护故障前窗口，故障触发异步落盘并支持离线回放对账。

## 架构特点（目标设计）

- **Linux Native First**：`roboedge_core` 零 ROS 2 依赖、零第三方动态库强依赖（纯 C++20 STL + Linux POSIX），可独立构建、测试并交叉编译至 ARM64。
- **双运行形态**：原生守护服务 `roboedge-daemon` 与 ROS 2 适配入口 `roboedge-ros` 复用同一核心库。
- **控制面与数据面分离**：通过 `AF_UNIX + SOCK_SEQPACKET` 与 JSON 提供非阻塞管理查询接口（`roboedge-cli`）。

## 里程碑路线

- **M0（Week 1）**：最小 CMake 工程、`SerialTransport`（PTY + 双 CH340G）+ `UdpTransport` + 最小模拟器 + ARM64 交叉编译冒烟。
- **M1（Week 2–4）**：双协议解析（Binary + Modbus RTU `0x03`）+ 单 Reactor + 设备状态机与退避重连 + UDS 控制面 + 有界隔离流水线（Native 模式闭环）。
- **M2（Week 5–6）**：`roboedge_ros` 独立适配包 + `tc netem` 弱网 QoS 与发布线程隔离实验。
- **M3（Week 7–8）**：`FaultRecorder` 异步故障快照 + `roboedge-replay` 离线回放与截断恢复（功能冻结）。
- **M4（Week 9–11）**：控制变量压测报告、Sanitizer/长时间稳态测试、ARM64 QEMU 验证、`systemd` 模板与文档收口。

## 核心管理文档

- [PROJECT_CONTEXT.md](PROJECT_CONTEXT.md)：项目定位、环境基线与约束
- [PLAN.md](PLAN.md)：11 周路线、功能分层与里程碑验收标准
- [PROGRESS.md](PROGRESS.md)：当前阶段进度与阻塞跟踪
- [AGENTS.md](AGENTS.md)：人机与多 Agent 协作开发规范
- [docs/adr/README.md](docs/adr/README.md)：架构决策记录索引
