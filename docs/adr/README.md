# 架构决策记录（ADR）索引

下表为 RoboEdge V1.0 初始架构基线；重大架构变更须经负责人确认并补充独立 ADR 文档。

| 编号 | 决策主题 | 当前基线选型 | 状态 |
|---|---|---|---|
| ADR-001 | 总体架构 | 模块化单体（核心库 + 互斥 Native / ROS2 入口） | 基线 |
| ADR-002 | 核心库与 ROS2 边界 | `roboedge_core` 严格零 ROS2 依赖，通过 CMake `find_package` 导出复用 | 基线 |
| ADR-003 | I/O 模型 | 单 I/O Reactor Thread、`epoll LT` + `eventfd` + `timerfd` + 有限读预算 | 基线 |
| ADR-004 | Netlib 复用边界 | 仅借鉴思路或经逐行审查的最小组件，不引入完整 Netlib | 基线 |
| ADR-005 | 线程模型 | T1 I/O Reactor、T2/T3 分级输出、T4 Recorder、T5 ROS2 Runtime（基线可先单输出线程再实验升级） | 基线 |
| ADR-006 | 设备抽象 | `Transport`（保留 UART/UDP 语义）+ `Protocol` + `DeviceSession` | 基线 |
| ADR-007 | 扩展方式 | 静态工厂注册 + 静态 YAML 配置驱动（不做动态插件 ABI） | 基线 |
| ADR-008 | 数据所有权 | 小对象值/移动语义、单消费大对象 `unique_ptr`、多模块共享不可变缓冲、临时解析 `std::span` | 基线 |
| ADR-009 | 数据流隔离 | 共享 FIFO 作性能基线，目标方案为每流独立有界队列（条数+字节双上限） | 基线 |
| ADR-010 | 过载策略 | I/O Reactor 线程绝不因下游队列满阻塞等待；按流配置丢弃/覆盖策略 | 基线 |
| ADR-011 | 设备状态机 | `ConnectionState` 与 `DataHealth` 正交分离 + 指数退避重连 | 基线 |
| ADR-012 | 故障记录 | 解析前旁路记录（`RX/TX/TIMEOUT/SESSION/FAULT`）+ 有界环形缓冲 + 异步快照 + CRC32 与截断恢复 | 基线 |
| ADR-013 | 离线回放 | 原始输入与协议事件 ASAP 离线回放与解析对账（不宣称多线程确定性重放） | 基线 |
| ADR-014 | ROS2 集成 | 独立 `roboedge_ros` 包 + `rclcpp` + `Fast DDS` + 标准消息/`DiagnosticArray` | 基线 |
| ADR-015 | 控制面 | `AF_UNIX + SOCK_SEQPACKET`（位于 `/tmp` 或 runtime 目录）+ 非阻塞 JSON | 基线 |
| ADR-016 | 部署与跨架构 | `systemd` 服务托管、`x86_64` 主开发 + `ARM64` 交叉编译与 QEMU 用户态自测 | 基线 |
| ADR-017 | 性能优化纪律 | 数据驱动优化，不提前无锁化或手写复杂内存池 | 基线 |
| ADR-018 | Qt / Agent 定位 | 非核心按需扩展（M3 冻结后视余力考虑只读 MCP 诊断） | 基线 |
| **ADR-019** | **主仓库与构建位置（决策 1A）** | 主仓库置于 WSL2 原生 `ext4`（`~/Code/RoboEdge`），彻底规避 Windows 9p 慢 I/O、空格路径与 UDS 限制 | **已确认** |
| **ADR-020** | **核心库第三方依赖隔离（决策 2A）** | `roboedge_core` 仅依赖 C++20 STL + Linux POSIX，日志经 Sink 回调注入；`spdlog`/`yaml-cpp`/`nlohmann-json` 仅放 `apps/` 边界层，确保从 M0 起零痛点 ARM64 交叉编译 | **已确认** |
