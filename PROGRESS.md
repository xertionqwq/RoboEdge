# RoboEdge 项目进度跟踪（PROGRESS）

- **当前阶段**：**M0（Week 1：最小可运行设备接入骨架）已归档交付（`11/11`）** — `m0-transport-foundation` 已归档且 5 份主规格通过 `--strict`；准备进入 **M1a（Week 2：Binary + Modbus RTU 工业协议解析）**
- **最近更新**：2026-12-17
- **主仓库路径**：`~/Code/RoboEdge`（WSL2 Ubuntu 26.04.1 LTS 原生 ext4）

## 已完成事项

- [x] 完成背景、目标与 `seven-expiration` 探索周核心实测文档对齐
- [x] 完成本机与 WSL2 编译链、依赖库、ROS 2 Lyrical、ARM64 工具链及内核模块只读核查
- [x] 拍板关键前置决策：**1A**（WSL2 原生 ext4 主仓库）、**2A**（`roboedge_core` 零第三方强依赖）与 **方案 A** 目录结构
- [x] 初始化 Git 仓库与核心管理文档（`PROJECT_CONTEXT.md`、`AGENTS.md`、`PLAN.md`、`PROGRESS.md`、`README.md`、`docs/adr/README.md`）
- [x] 完成 Week 1（M0）技术学习笔记（`docs/learning/week01-linux-device-io.md`）与 Archify M0 交互式架构图解
- [x] 完成 OpenSpec 变更 `m0-transport-foundation` 撰写、Codex 只读边界评审（合入 MF-1~MF-7 与 4 项澄清）并通过 `openspec validate --strict`
- [x] 完成 M0 全部核心库、模拟器与测试落地并通过双架构 + Sanitizer 全量回归：
  - 核心库：`core/include/roboedge/base/{unique_fd,io_result,time,log_sink}.hpp`、`core/src/base/log_sink.cpp`、`core/include/roboedge/transport/{serial_transport,udp_transport}.hpp`、`core/src/transport/{serial_transport,udp_transport}.cpp`
  - 构建与工具：`CMakeLists.txt`、`cmake/toolchains/aarch64-linux-gnu.cmake`、`tools/simulator/main.cpp`（`roboedge-sim`）
  - 测试：`tests/unit/{unique_fd_test,serial_transport_test,udp_transport_test}.cpp`、`tests/integration/transport_integration_test.cpp`
- [x] 完成独立 Code Review 与中文注释打磨（`UdpTransport::close()` 清零 `local_` + `MSG_NOSIGNAL`、`ptsname_r` 线程安全替换、`time.hpp` 显式 `int64_t` 转换、`SerialTransport` 回读失败接入 `LogSink`、公开头文件中文契约注释）
- [x] 根治 WSL2 串口免 `chown` 权限（`xertion` 加入 `dialout` 组），落地双 CH340G 动态穿透脚本（`tools/hardware/ch340g-wsl.ps1`）与联调手册（`docs/guides/ch340g-wsl-passthrough.md`）
- [x] **完成任务 `6.3` 双 CH340G 真实物理串口双向逐字节对账与物理波特率失配对照实测**
- [x] 完成 `openspec archive`（归档至 `openspec/changes/archive/2026-12-17-m0-transport-foundation/`，5 份主规格 `openspec/specs/*` 通过 `--strict`）与 M0 首个 Git 提交

## M0 实测验证记录（2026-12-15 ~ 2026-12-17，均零编译告警）

| 验证项 | 命令 / 环境 | 实测结果 |
|---|---|---|
| x86_64 独立核心库（`TESTS=OFF`） | `cmake -S . -B build/x86_64-notests -G Ninja -DROBOEDGE_BUILD_TESTS=OFF` | 零告警编出 `libroboedge_core.a`（3 `.o`）与 `roboedge-sim`；`readelf -d` 仅依赖 `libstdc++/libgcc_s/libc` |
| x86_64 全量测试（`TESTS=ON`） | `ctest --test-dir build/x86_64 --output-on-failure -V` | **4/4 测试集、27/27 用例通过**（`unique_fd` 7 + `serial` 10 + `udp` 9 + `integration` 1） |
| ARM64 独立核心库（`TESTS=OFF`） | `aarch64-linux-gnu.cmake` + `-DROBOEDGE_BUILD_TESTS=OFF` | `ELF 64-bit LSB pie executable, ARM aarch64`；`readelf -d` 仅系统基础库 |
| ARM64 全量测试（QEMU） | `aarch64-linux-gnu.cmake` + 本地 `/usr/src/googletest` + `qemu-aarch64 -L /usr/aarch64-linux-gnu` | **4/4 测试集、27/27 用例全部通过**（零联网、零宿主 multiarch 污染） |
| x86_64 ASan + UBSan 回归 | `-fsanitize=address,undefined -fno-omit-frame-pointer` | **4/4 测试集、27/27 用例全部通过**（0.29s，无内存泄漏/UB） |
| `roboedge-sim` 双架构 CLI 冒烟 | x86_64 与 `qemu-aarch64` 分别测试 `--help`、`--mode udp`、`--mode pty`（`READY`/`ACK`）+ `--mode serial-recv` | 双架构 UDP 5/5 帧、PTY+serial-recv 6/6 帧（72/72 B，`mismatched_bytes=0`）全部通过 |
| **双 CH340G 物理串口验收（任务 6.3）** | Windows `ch340g-wsl.ps1 -Action attach` 透传两块 CH340G（`1-3`/`1-7` → `/dev/ttyUSB0`/`/dev/ttyUSB1`，`dialout` 免 `chown`）+ `roboedge-sim --mode serial-send/serial-recv` | **方向 A**（`ttyUSB0→ttyUSB1`, `115200 8N1`）：`50/50` 帧、`600/600 B`、`mismatched_bytes=0`；<br>**方向 B**（`ttyUSB1→ttyUSB0`, `115200 8N1`）：`50/50` 帧、`600/600 B`、`mismatched_bytes=0`；<br>**失配对照**（发 `115200` / 收 `9600`, 20 帧）：精准收 `20/240 B`（12× 采样比）且 `mismatched_bytes=20` 超时失败（符合预期） |

## 协作会话追踪（Codex）

- **协作模型**：`gpt-6.3-astra`（通过本地 `codex` MCP Server，走 WSL ChatGPT 账户）
- **只读评审主会话 ID**：`01a274fe-5166-7ee3-a95a-5397c609ca5e`（已完成项目背景对齐与 M0 OpenSpec 边界评审）
- **写入开发主会话 ID**：`01a279a0-ad50-7d31-8e19-cc8e5a1bbc44`（已完成 M0 集成测试与最新上下文自动压缩，供后续 `codex_reply` 续聊）

## 当前阻塞 / 待办提醒

- 无阻塞；M0 较原计划（12.21）提前 4 天完成全量软硬件闭环。
- 后续阶段待确认按需安装的系统包（未获确认前不自动安装）：Week 3 控制面需 `nlohmann-json3-dev`；Week 6/9 排障按需考虑 `strace`/`tshark`。

## 下一步行动

1. 绑定 GitHub 远端仓库后推送 `main` 分支，并同步回 Windows 侧工作区。
2. 启动 **M1a（Week 2：BinarySensorProtocol + Modbus RTU `0x03/0x83`）** 学习卡片、Archify 图解与 OpenSpec 契约设计。
