# Spec Delta: transport-simulator

## Purpose

提供最小可运行的命令行模拟与物理串口验证工具（`roboedge-sim`），支持 PTY 虚拟串口双向握手发送、IPv4 UDP 数据报发送，以及面向双 CH340G 物理串口验收的原始发送与接收对账模式。

## ADDED Requirements

### Requirement: PTY 虚拟串口双向握手模拟发送模式
系统 SHALL 支持以命令行参数启动 PTY 模拟发送模式，创建一对伪终端（`/dev/ptmx` 与 `/dev/pts/N`）、打印并立即 flush 从端路径，并支持通过标准输入双向握手（等待 `READY` 后发送、发送完等待 `ACK` 或超时后再关闭 master）以避免接收端尚未完成 raw 配置导致首包被改写或过早关闭 master 冲掉尾包。

#### Scenario: 按 READY/ACK 双向握手发送有限条数据后有序退出
- **WHEN** 以 PTY 模式启动 `roboedge-sim` 并由外部接收端完成打开、raw 配置与回读校验后向其标准输入发送 `READY`，读齐全部数据后再发送 `ACK`
- **THEN** `roboedge-sim` 收到 `READY` 后按约定间隔发送全部序号负载（正确处理部分写入与 `EAGAIN`），收到 `ACK`（或达到明确配置的等待上限）后关闭 master 并以退出码 `0` 退出

### Requirement: UDP 数据报模拟发送模式
系统 SHALL 支持以命令行参数启动 UDP 模拟发送模式，向指定目标 IPv4 地址与端口按约定间隔发送指定条数、可核对序号的 UDP 数据报后以退出码 `0` 退出。

#### Scenario: 向本地 UDP 端点发送有限条数据报
- **WHEN** 以 UDP 模式启动 `roboedge-sim` 并指向已监听的 `127.0.0.1:<port>`
- **THEN** 目标端点可收到全部预期条数的数据报且内容序号完整，工具发送完成后退出码为 `0`

### Requirement: 真实物理串口发送与接收对账模式
系统 SHALL 支持向指定物理串口（如 `/dev/ttyUSB0`）发送可核对测试序列，并支持对应的物理串口接收对账模式（如 `--mode serial-recv`），以便在双 CH340G 硬件接入后直接执行端到端物理环回验收。

#### Scenario: 物理串口收发双端对账
- **WHEN** 一端以物理串口发送模式打开 `/dev/ttyUSB0`，另一端以物理串口接收模式打开 `/dev/ttyUSB1`（相同波特率）
- **THEN** 接收端复用 `SerialTransport` 接收全部字节并逐字节核对完整性，输出收发统计与通过/失败退出码
