# Spec Delta: cross-arch-build

## Purpose

确立 RoboEdge M0 起持续生效的 CMake 工程布局（方案 A）、零第三方强依赖核心库边界、零告警编译质量门禁、x86_64 与 ARM64 跨架构本地源码 GoogleTest 验证及物理串口独立验收契约。

## ADDED Requirements

### Requirement: 方案 A 目录结构与核心库彻底解耦构建
系统 SHALL 采用方案 A 目录组织（`core/include/roboedge/{base,transport}/`、`core/src/{base,transport}/`、`tools/simulator/`、`tests/{unit,integration}/`、`cmake/toolchains/`），确保 `roboedge_core` 仅依赖 C++20 STL 与 Linux POSIX；当 `ROBOEDGE_BUILD_TESTS=OFF` 时完全跳过 GoogleTest 查找、加载与测试目标创建。

#### Scenario: 关闭测试独立构建核心库零外部依赖
- **WHEN** 以 `-DROBOEDGE_BUILD_TESTS=OFF` 配置并构建 `roboedge_core`（无论 x86_64 或 ARM64 工具链）
- **THEN** CMake 不查找也不加载 `/usr/src/googletest` 或任何第三方库，构建成功且暴露 `roboedge::core` 别名及公开头文件边界
- **AND** 审计静态库归档成员与链接依赖、并对最终可执行文件使用 `readelf -d` 确认无 `spdlog`/`yaml-cpp`/`nlohmann_json`/`rclcpp`/`gtest` 动态依赖

### Requirement: C++20 严格告警门禁
系统 SHALL 仅对项目自研目标启用 C++20 与 `-Wall -Wextra -Wpedantic`（不污染第三方源码目标），且原生与交叉编译均不得产生编译告警。

#### Scenario: 原生与交叉编译均零告警通过
- **WHEN** 使用 `g++`（x86_64）与 `aarch64-linux-gnu-g++`（ARM64）配合 Ninja 构建全部 M0 目标
- **THEN** 两个架构下的项目自研源码均零告警编译通过

### Requirement: 进程内双路并发接收集成验证与防竞态握手
系统 SHALL 提供采用进程内模拟发端的自动化集成测试，在明确双向握手（接收端完成 raw 配置后再发、收齐核验后再关 master）与有界超时约束下，使用简单 `poll` 循环同时接收 PTY 与 IPv4 UDP 并发数据并逐字节对账，不依赖外部子进程派生以免在 `qemu-aarch64` 下触发 `Exec format error`。

#### Scenario: PTY 与 UDP 双路并发接收零竞态对账
- **WHEN** 在 x86_64 原生环境或 `qemu-aarch64` 下运行双路集成测试
- **THEN** 测试在有界超时内收齐两路全部预期字节并逐字节核对一致，无固定 `sleep` 猜测就绪，无首尾包丢失或未回收句柄

### Requirement: ARM64 交叉编译与 QEMU 用户态验证
系统 SHALL 提供 `cmake/toolchains/aarch64-linux-gnu.cmake`（同时配置 C/CXX 交叉编译器、`CMAKE_FIND_ROOT_PATH=/usr/aarch64-linux-gnu`、`PROGRAM=NEVER`、`LIBRARY/INCLUDE/PACKAGE=ONLY`，不强设 `CMAKE_SYSROOT`，设置 `CMAKE_CROSSCOMPILING_EMULATOR` 为 `qemu-aarch64;-L;/usr/aarch64-linux-gnu`），开启测试时从本机 `/usr/src/googletest` 源码构建目标架构 GTest（关 `BUILD_GMOCK`/`INSTALL_GTEST` 并链接 `Threads::Threads`），并通过目标形式 `add_test` 配置超时在 `qemu-aarch64` 下跑通全套测试及 `roboedge-sim` 独立 CLI 冒烟。

#### Scenario: ARM64 交叉构建、ELF 核验与 QEMU 全绿
- **WHEN** 使用 `aarch64-linux-gnu.cmake` 构建全部 M0 目标、核验 ELF 架构、执行 `ctest --output-on-failure` 并显式通过 `qemu-aarch64 -L /usr/aarch64-linux-gnu` 冒烟运行 `roboedge-sim`
- **THEN** `file` / `readelf` 确认产物为 `ELF 64-bit LSB ... ARM aarch64`，全部单元测试、进程内双路集成测试与 `roboedge-sim` CLI 冒烟均通过

### Requirement: 双 CH340G 物理串口独立验收边界
系统 SHALL 将双 CH340G 真实物理串口双向收发验证保留为独立于常规 CTest 的实机验收步骤，硬件未接入时如实记录未验证，绝不用 PTY 结果替代。

#### Scenario: 硬件接入后执行双 CH340G 物理收发对账
- **WHEN** 双 CH340G 挂载至 WSL2（如 `/dev/ttyUSB0` 与 `/dev/ttyUSB1`）并分别运行 `roboedge-sim` 的物理串口发送与接收对账模式
- **THEN** 两块物理串口完成双向原始字节收发逐字节核对，实测现象与结果单独记录于 `PROGRESS.md`
