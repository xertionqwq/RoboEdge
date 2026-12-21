#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace roboedge {

// 定义数据模块边界长度，单位 B
inline constexpr std::byte kBinarySensorMagic0{0xAA};
inline constexpr std::byte kBinarySensorMagic1{0x55};
inline constexpr std::uint8_t kBinarySensorVersion = 1;
inline constexpr std::size_t kBinarySensorHeaderBytes = 16; // 帧头一共 16 B
inline constexpr std::size_t kBinarySensorCrcBytes = 2; // 检验位 2 B
inline constexpr std::size_t kBinarySensorMaxPayload = 256; // 业务数据容量定死
inline constexpr std::size_t kBinarySensorMaxFrameBytes =
    kBinarySensorHeaderBytes + kBinarySensorMaxPayload + kBinarySensorCrcBytes;
inline constexpr std::size_t kBinarySensorStreamBufferCapacity = 1024;

// 协议版本固定为 kBinarySensorVersion (1)，编码时自动写入、解码时严格校验。
struct BinarySensorFrame {
    std::uint8_t msg_type{0}; // 数据类型，后续靠此映射解码
    std::uint16_t sequence{0}; // 序列号，解决乱序丢包
    std::uint64_t device_timestamp_ns{0}; // 设备产生数据的时间戳
    std::uint16_t payload_len{0}; // 业务数据长度
    std::array<std::byte, kBinarySensorMaxPayload> payload{}; // 定长业务数据

    // 手动组帧时长度可能尚未校验，借用视图始终限于数组内部。
    [[nodiscard]] constexpr std::span<const std::byte> payload_view() const noexcept {
        return {payload.data(), std::min<std::size_t>(payload_len, payload.size())};
    }
};

enum class CodecStatus : std::uint8_t {
    Ok,
    BufferTooSmall,
    InvalidLength,
    InvalidMagic,
    InvalidVersion,
    PayloadTooLarge,
    CrcMismatch,
};

// 编码失败时 out_size 为 0。解码要求恰好一帧，失败时保持 out 不变。
[[nodiscard]] CodecStatus encode_binary_sensor_frame(const BinarySensorFrame& frame,
                                                     std::span<std::byte> out,
                                                     std::size_t& out_size) noexcept;
[[nodiscard]] CodecStatus decode_binary_sensor_frame(std::span<const std::byte> datagram,
                                                     BinarySensorFrame& out) noexcept;

// 当前协议解析状态
enum class ParseStatus : std::uint8_t {
    NeedMoreData,
    InvalidHeader,
    CrcMismatch,
    FrameReady,
};

struct ParserMetrics {
    std::uint64_t frames_ok{0};
    std::uint64_t header_errors{0};
    std::uint64_t crc_errors{0};
    std::uint64_t discarded_bytes{0};
};

class BinarySensorStreamParser {
public:
    // 按返回值推进输入。解析至 NeedMoreData 后，至多残留一帧缺 1 字节的数据。
    [[nodiscard]] std::size_t feed(std::span<const std::byte> chunk) noexcept;
    // 仅 FrameReady 写出一帧。错误已滑步，可立即继续解析。
    [[nodiscard]] ParseStatus try_parse(BinarySensorFrame& out) noexcept;
    // 会话切换只清残留，不计入丢弃量，也不清零历史指标。
    void reset() noexcept { head_ = tail_ = 0; }

    [[nodiscard]] const ParserMetrics& metrics() const noexcept { return metrics_; }
    [[nodiscard]] std::size_t buffered_bytes() const noexcept { return tail_ - head_; }
    [[nodiscard]] std::size_t writable_bytes() const noexcept {
        return buffer_.size() - buffered_bytes();
    }

private:
    // 有效字节始终连续占据 [head_, tail_)，头部空间可在下次写入时回收。
    std::array<std::byte, kBinarySensorStreamBufferCapacity> buffer_{};
    std::size_t head_{0};
    std::size_t tail_{0};
    ParserMetrics metrics_{};
};

}  // namespace roboedge
