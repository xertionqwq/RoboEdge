# RoboEdge 项目进度跟踪（PROGRESS）

- **当前阶段**：**M1a-1（Week 2 切片 1：字节编解码 + CRC16 + `BinarySensorProtocol`）已归档交付（`3/3`）** — `m1a-1-binary-sensor-protocol` 已归档且 6 份主规格通过 `--strict`；准备进入 **M1a-2（`ModbusRtuProtocol`：`0x03`/`0x83` 主站单事务状态机）**
- **最近更新**：2026-12-21
- **主仓库路径**：`~/Code/RoboEdge`（WSL2 Ubuntu 26.04.1 LTS 原生 ext4）

## 已完成事项

### M0（Week 1：最小可运行设备接入骨架 — 已归档）
- [x] 完成背景、目标与 `seven-expiration` 探索周核心实测文档对齐及 WSL2/ROS2/ARM64 环境只读核查
- [x] 拍板关键前置决策：**1A**（WSL2 原生 ext4 主仓库）、**2A**（`roboedge_core` 零第三方强依赖）与 **方案 A** 目录结构
- [x] 初始化 Git 仓库与核心管理文档、Week 1 学习笔记及 Archify M0 交互式架构图解
- [x] 完成 `m0-transport-foundation` 全部核心库、模拟器、27 个测试及双 CH340G 物理串口双向逐字节/失配对照实测，并落地 `ch340g-wsl.ps1` 免 `chown` 穿透工具
- [x] 完成 `m0-transport-foundation` OpenSpec 归档（5 份主规格 `--strict` 通过）与 M0 首个 Git 提交（`01496f8`）

### M1a-1（Week 2 切片 1：字节编解码 + CRC16 + `BinarySensorProtocol` — 已归档）
- [x] 升级长期协作规范（`AGENTS.md` & `PLAN.md`）：引入微切片拆解、四步门禁、Codex 挑刺三级滤网、`L1/L2/L3` 三档参与制、`tools/experiments/` 实验隔离及 `docs/tech/` 领地保护
- [x] 完成 M1a-1（`L2` 标准档）Step 1 概念微课与设计拍板（`1A` 全帧小端 / `2A` 拉模型两步式 / `3A` 定长零堆分配载荷）及 2 项坏场景对齐
- [x] 完成极简微 OpenSpec `m1a-1-binary-sensor-protocol`（`--strict` 通过）并落地核心生产代码（361 行）与单元测试（401 行，23 个用例）：
  - 核心库：`core/include/roboedge/protocol/{byte_codec,crc16,binary_sensor_protocol}.hpp`、`core/src/protocol/{crc16,binary_sensor_protocol}.cpp`
  - 测试：`tests/unit/binary_sensor_protocol_test.cpp`
- [x] 完成独立三端构建与 Sanitizer 全量回归、Code Review（补零长度 `memcpy`/`memmove` 护卫与固定版本号契约注释）及个人精读笔记（`docs/tech/week02.md`）
- [x] 完成 `m1a-1-binary-sensor-protocol` OpenSpec 归档（`openspec/changes/archive/2026-12-21-m1a-1-binary-sensor-protocol/`，6 份主规格通过 `--strict`）

## 实测验证记录（均 `-Wall -Wextra -Wpedantic` 零告警）

### M1a-1 验证记录（2026-12-18）

| 验证项 | 命令 / 环境 | 实测结果 |
|---|---|---|
| x86_64 独立核心库（`TESTS=OFF`） | `cmake -S . -B build/x86_64-notests -G Ninja -DROBOEDGE_BUILD_TESTS=OFF` | 零告警编出 `libroboedge_core.a`（5 `.o`）与 `roboedge-sim`；`readelf -d` 仅依赖 `libstdc++/libgcc_s/libc` |
| x86_64 全量测试（`TESTS=ON`） | `ctest --test-dir build/x86_64 --output-on-failure` | **5/5 测试集、50/50 用例通过**（0.17s，含新增 `binary_sensor_protocol_test` 23/23） |
| ARM64 独立核心库（`TESTS=OFF`） | `aarch64-linux-gnu.cmake` + `-DROBOEDGE_BUILD_TESTS=OFF` | `ELF 64-bit LSB pie executable, ARM aarch64`；`readelf -d` 仅系统基础库 |
| ARM64 全量测试（QEMU） | `aarch64-linux-gnu.cmake` + 本地 `/usr/src/googletest` + `qemu-aarch64 -L /usr/aarch64-linux-gnu` | **5/5 测试集、50/50 用例全部通过**（含新增 23/23） |
| x86_64 ASan + UBSan 回归 | `-fsanitize=address,undefined -fno-omit-frame-pointer -g` | **5/5 测试集、50/50 用例全部通过**（0.22s，零内存/UB 告警） |

### M0 验证记录（2026-12-15 ~ 2026-12-17）

| 验证项 | 命令 / 环境 | 实测结果 |
|---|---|---|
| 双架构 + ASan/UBSan 全量测试 | x86_64 / ARM64 QEMU / ASan+UBSan | 4/4 测试集、27/27 用例全通过；`roboedge-sim` 双架构 UDP 5/5 帧 & PTY 6/6 帧全绿 |
| **双 CH340G 物理串口验收（任务 6.3）** | Windows `ch340g-wsl.ps1 -Action attach`（`ttyUSB0`/`ttyUSB1`，`dialout` 免 `chown`）+ `roboedge-sim` | 正反双向 `115200 8N1` 各 `50/50` 帧（`600/600 B`, `mismatched_bytes=0`）；失配对照（发 `115200`/收 `9600`）精准采到 12× 采样比全错字节与超时 |

## 协作会话追踪（Codex）

- **协作模型与桥接**：`gpt-6.3-astra`（通过本地 `codex` MCP Server **v1.2.0**，支持软等待 + `codex_wait` 接力与 `reasoning_effort` 按需调档，走 WSL ChatGPT 账户）
- **只读评审参考会话 ID**：`01a274fe-5166-7ee3-a95a-5397c609ca5e`
- **近期写入会话 ID**：`01a28880-68df-7ba0-a75c-a032e86d18d2`（M1a-1 单测写入）

## 当前阻塞 / 待办提醒

- 无阻塞。
- 后续阶段待确认按需安装的系统包（未获确认前不自动安装）：Week 3 控制面需 `nlohmann-json3-dev`；Week 6/9 排障按需考虑 `strace`/`tshark`。

## 下一步行动

1. 确定 **M1a-2（`ModbusRtuProtocol`：`0x03`/`0x83` 主站单事务状态机 + 超时与迟到响应边界）** 参与档位（`L1`/`L2`/`L3`）并开启 Step 1 概念微课（Step 2 计划触发 1 轮 Codex 只读挑刺 + 三级滤网）。
2. M1a-2 完成后落地候选 A 最小双跑对照实验 `tools/experiments/exp_modbus_late_response`（`ROBOEDGE_BUILD_EXPERIMENTS=OFF` 隔离）。
3. 推进 **M1a-3**（`roboedge-sim` 协议模式与双 CH340G 真串口端到端协议联调），收官 M1a。
