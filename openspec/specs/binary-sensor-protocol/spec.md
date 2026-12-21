# binary-sensor-protocol Specification

## Purpose

在 `roboedge_core` 中提供无第三方依赖的显式大小端字节编解码原语、`CRC-16/MODBUS` 校验、固定格式小端二进制传感器帧编解码（含 UDP 单帧严格校验）及有界增量字节流拆帧重同步解析器。

## Requirements

### Requirement: 显式大小端字节编解码与标准 CRC-16/MODBUS 校验
`roboedge_core` SHALL 提供显式按字节序读写的 `u16`/`u32`/`u64`（LE 与 BE）编解码原语及 `CRC-16/MODBUS` 校验函数（反射多项式 `0xA001`、初值 `0xFFFF`、无最终异或），严禁通过结构体强转或非对齐内存访问解析协议字节。

#### Scenario: 标准测试向量与大小端互逆校验
- **WHEN** 对 ASCII 字节序列 `"123456789"` 调用 `crc16_modbus` 并对空输入调用 `crc16_modbus`，同时对 `u16`/`u32`/`u64` 执行 LE/BE 写入后回读
- **THEN** `"123456789"` 必须返回 `0x4B37`，空输入返回 `0xFFFF`，且 LE/BE 编解码结果严格按显式字节序互逆

### Requirement: 固定格式小端帧编解码与 UDP 单帧严格校验
系统 SHALL 按固定 16B 帧头（线上 `Magic = [0xAA, 0x55]`、`Version = 1`、`MsgType`、`Sequence` LE、`DeviceTimestampNs` LE、`PayloadLen` LE `<= 256`）+ 变长载荷 + 尾部 2B `CRC-16/MODBUS` LE（覆盖 Header 至 Payload 末尾）完成编码与无状态单帧解码；`BinarySensorFrame` 载荷采用 256B 定长栈数组以保证热路径零堆分配。

#### Scenario: 正常编解码与 UDP 数据报定界校验
- **WHEN** 编码合法帧并对完整数据报调用 `decode_binary_sensor_frame`，以及向 `decode_binary_sensor_frame` 传入尾部多出 1 字节、截断、版本非法、载荷超限或 CRC 错误的数据报
- **THEN** 合法数据报必须精确还原全部字段；长度不等于 `16 + PayloadLen + 2` 时返回 `InvalidLength`，版本非法返回 `InvalidVersion`，超限返回 `PayloadTooLarge`，CRC 错误返回 `CrcMismatch`

### Requirement: 有界增量流式拆帧与极端分片粘包处理
`BinarySensorStreamParser` SHALL 使用固定上限（1024B）的内部有界缓冲并提供两步拉模型接口（`feed()` 返回实际写入字节数、`try_parse()` 逐帧产出状态），在任意分片、多帧粘包及超大输入分片续喂场景下保持有界内存与零合法帧丢失。

#### Scenario: 单字节极度分片、跨喂入 Magic 拆开与多帧粘包
- **WHEN** 将多帧连续粘包按单字节逐次 `feed()`，且包含前导垃圾字节、跨 `feed()` 边界拆开的 `0xAA` | `0x55` 帧头，以及超过 1024B 的大数据块循环“喂入→抽干解析”
- **THEN** 所有合法帧必须按原顺序 100% 解析产出，末尾孤立 `0xAA` 不会被误当垃圾丢弃，且内部缓冲始终严格不超过 1024B、循环续喂永不卡死

### Requirement: 坏帧检测、1 字节滑步重同步与会话重置
当流解析器命中 `Magic` 但帧头非法（版本错误或 `PayloadLen > 256`）或 `CRC16` 失败时，SHALL 累计对应错误计数并严格仅滑步丢弃 1 字节（`Magic[0]`），保留后续全部字节以供重同步；同时提供 `reset()` 清空残留未完成字节而不清零累计指标。

#### Scenario: 仅 CRC 翻转与 `AA AA 55` 重叠伪帧头不误伤后续帧
- **WHEN** 输入包含 `[合法帧头+正确载荷+翻转 1 bit 的 CRC16]` 后紧跟合法帧 F2，或输入 `[0xAA, 0xAA, 0x55, ...合法帧...]`
- **THEN** 坏帧必须返回 `CrcMismatch` 并使 `crc_errors` 递增，1 字节滑步后必须完整救回紧跟其后的合法帧 F2，且 `AA AA 55` 重叠前缀不会跳过真帧头

#### Scenario: PayloadLen 位翻转增大至合法区间内的两种分支
- **WHEN** 帧 F1 的 `PayloadLen` 在传输中被篡改增大但仍满足 `<= 256`：① 紧跟合法帧 F2 到达；② 之后对端静默无数据并由上层触发 `reset()`
- **THEN** 分支①在凑满篡改长度后必须由 CRC16 捕获返回 `CrcMismatch`，且因仅滑步 1 字节而完整保留并成功解析紧随其后的 F2；分支②保持 `NeedMoreData`，调用 `reset()` 后清空残留缓冲并可立即正常解析新会话帧（累计指标保留）
