# M1a-1：字节编解码、CRC16 与二进制传感器增量解析协议

- **目标**：在 `roboedge_core` 新增无第三方依赖的显式字节序原语、`CRC-16/MODBUS` 校验与 `BinarySensorProtocol`，打通无边界字节流（UART/PTY）增量拆帧及定界数据报（UDP）严格单帧解码。
- **范围（1 个 Capability）**：`binary-sensor-protocol`（含 `byte_codec.hpp`、`crc16.{hpp,cpp}`、`binary_sensor_protocol.{hpp,cpp}` 及对应 GoogleTest）。
- **明确不做**：不引入 `ModbusRtuProtocol`（归 M1a-2）、不抽象统一 `IProtocol` 虚基类（归 M1b）、不改 `tools/simulator`（归 M1a-3）、不涉及任何线程或动态内存池。
- **核心约束**：零堆分配热路径、严禁 `struct` 强转、单帧载荷与流缓冲显式有界、校验失败严格 1 字节滑步重同步。
