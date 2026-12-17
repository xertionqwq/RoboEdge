# Spec Delta: serial-transport

## Purpose

提供面向 Linux 字符设备（包括 POSIX PTY 虚拟串口与真实 USB 转串口硬件如 CH340G）的非阻塞原始串口打开、按掩码校验配置与收发能力，避免将 TCP 字节流语义误用到 Linux TTY 驱动。

## ADDED Requirements

### Requirement: 非阻塞原始串口打开与按掩码回读校验
系统 SHALL 以 `O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC` 方式打开串口设备，应用原始 8N1 无流控与 `VMIN=1, VTIME=0` 配置，并通过 `tcgetattr` 按位掩码回读复核关键属性；任何步骤失败时自动关闭句柄不得泄漏。

#### Scenario: 成功打开并按掩码校验原始 8N1 配置
- **WHEN** 使用合法的串口设备路径（如 PTY 从端或 `/dev/ttyUSB*`）与受支持波特率打开串口
- **THEN** 系统应用 `cfmakeraw` 原始模式、禁用 `IXOFF`/`IXANY`/`OPOST`、设置 8N1（`CS8 | CREAD | CLOCAL`，禁用 `PARENB`/`CSTOPB`/`CRTSCTS`）与 `VMIN=1, VTIME=0`
- **AND** 回读 `tcgetattr` 按位掩码校验波特率（`cfgetispeed`/`cfgetospeed`）、上述关键标志位及 `VMIN`/`VTIME`（禁止整结构体或完整 flags 等值比较），校验通过后进入可读写状态

#### Scenario: 设备不存在、参数非法或重复打开时不泄漏 fd
- **WHEN** 传入不存在路径、不支持波特率、非 TTY 文件路径，或在已打开的 `SerialTransport` 上重复调用 `open()`
- **THEN** 打开操作返回明确错误状态（配置或重复打开返回 `InvalidArgument` 且 `sys_errno=0`，系统调用失败保留原始 `errno`）
- **AND** 不泄漏文件描述符且已打开对象在重复 `open()` 被拒绝时保持原有连接完整

### Requirement: 串口非阻塞空读、零长读写与真实断连语义
系统 SHALL 精确区分空缓冲区调用、缓冲区暂时无数据与底层链路/设备断开，防止 `n_tty` 行规程下的 `read()==0` 被误判或空写引发死循环。

#### Scenario: 已打开对象空缓冲读写直接返回 Ok(0)
- **WHEN** 对已打开的 `SerialTransport` 传入长度为 `0` 的缓冲区调用 `read()` 或 `write()`
- **THEN** 直接返回 `Ok` 与字节数 `0`，不发起底层系统调用

#### Scenario: 对端保持打开但暂无数据时返回 WouldBlock
- **WHEN** PTY 主端或物理串口对端保持打开且未发送任何字节，对已打开对象调用非空非阻塞 `read()`
- **THEN** 读取操作返回 `WouldBlock` 且传输字节数为 `0`
- **AND** 不得返回 `Disconnected`

#### Scenario: 发生挂断、设备移除或异常 0 字节返回时归一化处理
- **WHEN** 非空 `read()` 返回 `0`，或读写遇到 `EIO`/`ENODEV`/`ENXIO`/`EPIPE`；或非空 `write()` 返回 `0`
- **THEN** 非空 `read()==0` 映射为 `Disconnected`（`sys_errno=0`），`EIO`/`ENODEV`/`ENXIO`/`EPIPE` 归一化映射为 `Disconnected` 并保留原始 `errno`（自动化测试断言归一化后的 `Disconnected` 状态而非绑定单一 `errno`）
- **AND** 非空 `write()==0` 明确返回 `Error` 以防止上层无限重试

### Requirement: 原始字节流收发与对象状态边界
系统 SHALL 支持串口非阻塞原始字节读写以完整透传 `0x00` 至 `0xFF` 任意二进制字节，并明确未打开、移动后及重复关闭对象的状态行为。

#### Scenario: 透传包含控制字符的二进制负载
- **WHEN** 向已配置的串口写入包含 `0x00`、`0x03`（ETX）、`0x0D`（CR）、`0x0A`（LF）、`0x11`/`0x13`（XON/XOFF）与 `0xFF` 的字节序列并从对端读取
- **THEN** 对端收到的字节序列与发送端逐字节完全一致
- **AND** 写操作允许返回部分写入字节数 `Ok(n)` 或 `WouldBlock` 而不阻塞调用线程

#### Scenario: 未打开、移动后读写与重复关闭
- **WHEN** 对未打开或已被移动转移所有权的 `SerialTransport` 调用 `read()`/`write()`，或多次调用 `close()`
- **THEN** 读写操作返回 `InvalidArgument`（`sys_errno=0`）
- **AND** 重复 `close()` 为安全无操作
