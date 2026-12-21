#include "roboedge/protocol/binary_sensor_protocol.hpp"

#include "roboedge/protocol/byte_codec.hpp"
#include "roboedge/protocol/crc16.hpp"

#include <cstring>

namespace roboedge {
namespace {

constexpr std::size_t kMinFrameBytes = kBinarySensorHeaderBytes + kBinarySensorCrcBytes;
static_assert(kBinarySensorStreamBufferCapacity >= kBinarySensorMaxFrameBytes);

// 调用方已定位 Magic。版本一到即可拒绝坏头，长度字段则要等完整帧头。
CodecStatus check_header(std::span<const std::byte> bytes, std::uint16_t& payload_len) noexcept {
    if (bytes.size() < 3) {
        return CodecStatus::InvalidLength;
    }
    if (bytes[2] != std::byte{kBinarySensorVersion}) {
        return CodecStatus::InvalidVersion;
    }
    if (bytes.size() < kBinarySensorHeaderBytes) {
        return CodecStatus::InvalidLength;
    }
    payload_len = read_u16_le(bytes.subspan<14, 2>());
    return payload_len > kBinarySensorMaxPayload ? CodecStatus::PayloadTooLarge : CodecStatus::Ok;
}

// 仅接收已按合法载荷长度切出的完整单帧，CRC 从 Magic 算到载荷末尾。
CodecStatus decode_complete_frame(std::span<const std::byte> bytes, BinarySensorFrame& out) noexcept {
    const auto body = bytes.first(bytes.size() - kBinarySensorCrcBytes);
    if (crc16_modbus(body) != read_u16_le(bytes.last<kBinarySensorCrcBytes>())) {
        return CodecStatus::CrcMismatch;
    }

    const auto payload = body.subspan(kBinarySensorHeaderBytes);
    BinarySensorFrame frame{};  // 未使用的尾部保持为零，避免短帧带出上一帧的内容。
    frame.msg_type = std::to_integer<std::uint8_t>(bytes[3]);
    frame.sequence = read_u16_le(bytes.subspan<4, 2>());
    frame.device_timestamp_ns = read_u64_le(bytes.subspan<6, 8>());
    frame.payload_len = static_cast<std::uint16_t>(payload.size());
    if (!payload.empty()) {
        std::memcpy(frame.payload.data(), payload.data(), payload.size());
    }
    out = frame;
    return CodecStatus::Ok;
}

}  // namespace

CodecStatus encode_binary_sensor_frame(const BinarySensorFrame& frame, std::span<std::byte> out,
                                       std::size_t& out_size) noexcept {
    out_size = 0;
    if (frame.payload_len > kBinarySensorMaxPayload) {
        return CodecStatus::PayloadTooLarge;
    }
    const auto size = kMinFrameBytes + frame.payload_len;
    if (out.size() < size) {
        return CodecStatus::BufferTooSmall;
    }

    auto bytes = out.first(size);
    // 先搬载荷，允许输出区与输入载荷重叠。
    if (frame.payload_len > 0) {
        std::memmove(bytes.data() + kBinarySensorHeaderBytes, frame.payload.data(), frame.payload_len);
    }
    bytes[0] = kBinarySensorMagic0;
    bytes[1] = kBinarySensorMagic1;
    bytes[2] = std::byte{kBinarySensorVersion};
    bytes[3] = std::byte{frame.msg_type};
    write_u16_le(bytes.subspan<4, 2>(), frame.sequence);
    write_u64_le(bytes.subspan<6, 8>(), frame.device_timestamp_ns);
    write_u16_le(bytes.subspan<14, 2>(), frame.payload_len);
    const auto crc = crc16_modbus(bytes.first(size - kBinarySensorCrcBytes));
    write_u16_le(bytes.last<kBinarySensorCrcBytes>(), crc);
    out_size = size;
    return CodecStatus::Ok;
}

CodecStatus decode_binary_sensor_frame(std::span<const std::byte> datagram,
                                       BinarySensorFrame& out) noexcept {
    if (datagram.size() < kMinFrameBytes) {
        return CodecStatus::InvalidLength;
    }
    if (datagram[0] != kBinarySensorMagic0 || datagram[1] != kBinarySensorMagic1) {
        return CodecStatus::InvalidMagic;
    }
    std::uint16_t payload_len{};
    const auto status = check_header(datagram, payload_len);
    if (status != CodecStatus::Ok) {
        return status;
    }
    if (datagram.size() != kMinFrameBytes + payload_len) {
        return CodecStatus::InvalidLength;
    }
    return decode_complete_frame(datagram, out);
}

std::size_t BinarySensorStreamParser::feed(std::span<const std::byte> chunk) noexcept {
    if (head_ == tail_) {
        head_ = 0;
        tail_ = 0;
    } else if (chunk.size() > buffer_.size() - tail_ && head_ > 0) {
        const auto remaining = buffered_bytes();
        std::memmove(buffer_.data(), buffer_.data() + head_, remaining);
        head_ = 0;
        tail_ = remaining;
    }
    const auto count = std::min(chunk.size(), buffer_.size() - tail_);
    if (count > 0) {
        std::memcpy(buffer_.data() + tail_, chunk.data(), count);
        tail_ += count;
    }
    return count;
}

ParseStatus BinarySensorStreamParser::try_parse(BinarySensorFrame& out) noexcept {
    // 逐字节找 Magic，保留跨块的孤立 AA，也能命中 AA AA 55 的第二个 AA。
    while (head_ < tail_) {
        if (buffer_[head_] == kBinarySensorMagic0 &&
            (buffered_bytes() == 1 || buffer_[head_ + 1] == kBinarySensorMagic1)) {
            break;
        }
        ++head_;
        ++metrics_.discarded_bytes;
    }
    if (head_ == tail_) {
        reset();
        return ParseStatus::NeedMoreData;
    }

    const std::span<const std::byte> bytes{buffer_.data() + head_, buffered_bytes()};
    std::uint16_t payload_len{};
    const auto status = check_header(bytes, payload_len);
    if (status == CodecStatus::InvalidLength) {
        return ParseStatus::NeedMoreData;
    }
    if (status != CodecStatus::Ok) {
        ++metrics_.header_errors;
        ++metrics_.discarded_bytes;
        ++head_;
        return ParseStatus::InvalidHeader;
    }

    const auto size = kMinFrameBytes + payload_len;
    if (bytes.size() < size) { // 帧头不够/业务数据不够
        return ParseStatus::NeedMoreData;
    }
    if (decode_complete_frame(bytes.first(size), out) != CodecStatus::Ok) {
        // 长度字段即使在合法范围内也可能已损坏，按声明长度跳过会吞掉下一帧。
        ++metrics_.crc_errors;
        ++metrics_.discarded_bytes;
        ++head_;
        return ParseStatus::CrcMismatch;
    }
    ++metrics_.frames_ok;
    head_ += size;
    if (head_ == tail_) {
        reset();
    }
    return ParseStatus::FrameReady;
}

}  // namespace roboedge
