# M1a-1 核心设计（极简版）

## 1. 线格式（全帧小端，已拍板 1A）
`[Magic 2B: 0xAA 0x55][Ver 1B: 1][MsgType 1B][Seq 2B LE][DevTsNs 8B LE][PayloadLen 2B LE (<=256)][Payload N B][CRC16 2B LE]`
- 总长：`18 .. 274 B`；CRC16 覆盖 `[Magic[0] .. Payload 末尾]` 全部 `16 + PayloadLen` 字节，算法为 `CRC-16/MODBUS`（`0xA001` / `0xFFFF` / 256 项 `constexpr` 查表）。

## 2. 核心接口签名（已拍板 2A + 3A）
- `core/include/roboedge/protocol/byte_codec.hpp`
  - `read_u16_le/be`, `read_u32_le/be`, `read_u64_le/be`（入参 `std::span<const std::byte, 2/4/8>`）
  - `write_u16_le/be`, `write_u32_le/be`, `write_u64_le/be`（入参 `std::span<std::byte, 2/4/8>`）
- `core/include/roboedge/protocol/crc16.hpp` / `core/src/protocol/crc16.cpp`
  - `std::uint16_t crc16_modbus(std::span<const std::byte> data, std::uint16_t init = 0xFFFFU) noexcept;`
- `core/include/roboedge/protocol/binary_sensor_protocol.hpp` / `core/src/protocol/binary_sensor_protocol.cpp`
  - 常量：`kBinarySensorMagic0 = 0xAA`, `kBinarySensorMagic1 = 0x55`, `kBinarySensorVersion = 1`, `kBinarySensorHeaderBytes = 16`, `kBinarySensorCrcBytes = 2`, `kBinarySensorMaxPayload = 256`, `kBinarySensorMaxFrameBytes = 274`, `kBinarySensorStreamBufferCapacity = 1024`。
  - `struct BinarySensorFrame`：定长 `std::array<std::byte, 256> payload{}` + `payload_len` + `payload_view()`（零堆分配）。
  - `CodecStatus encode_binary_sensor_frame(const BinarySensorFrame&, std::span<std::byte> out, std::size_t& out_size) noexcept;`
  - `CodecStatus decode_binary_sensor_frame(std::span<const std::byte> datagram, BinarySensorFrame& out) noexcept;`
  - `class BinarySensorStreamParser`：
    - `std::size_t feed(std::span<const std::byte> chunk) noexcept;`
    - `ParseStatus try_parse(BinarySensorFrame& out) noexcept;`
    - `void reset() noexcept;`（仅清残留缓冲，保留累计指标）
    - `const ParserMetrics& metrics() const noexcept;` / `std::size_t buffered_bytes() const noexcept;` / `std::size_t writable_bytes() const noexcept;`

## 3. 关键不变量与错误映射
- **线性双游标有界缓冲**：内部 `std::array<std::byte, 1024>` + `head_`/`tail_`，写入前若尾部空间不足且 `head_ > 0` 则 `memmove` 紧缩一次，保证解析视图连续无折返。
- **循环续喂不卡死不变量**：每次 `try_parse()` 抽干至 `NeedMoreData` 后，缓冲剩余字节恒 `< 274 B`，故 `writable_bytes() >= 751 B > 0`。
- **错误映射**：
  - 前导垃圾（不含 `AA 55`，保留末尾孤立 `0xAA`）：内部跳过并计入 `discarded_bytes`，返回 `NeedMoreData`；
  - 命中 `AA 55` 但 `Ver != 1` 或 `PayloadLen > 256`：`header_errors++`, `discarded_bytes++`, `head_ += 1`，返回 `InvalidHeader`；
  - 凑齐帧但 CRC 不匹配：`crc_errors++`, `discarded_bytes++`, `head_ += 1`，返回 `CrcMismatch`。
