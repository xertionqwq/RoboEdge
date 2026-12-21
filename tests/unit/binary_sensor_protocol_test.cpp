#include "roboedge/protocol/binary_sensor_protocol.hpp"
#include "roboedge/protocol/byte_codec.hpp"
#include "roboedge/protocol/crc16.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace roboedge {
namespace {

using B = std::byte;
using Bytes = std::vector<B>;

// 读写分别与固定线字节对照，避免两端同时颠倒字节序却仍能互逆。
TEST(ByteCodecTest, U16WireOrder) {
    constexpr std::array le{B{0xEF}, B{0xCD}};
    constexpr std::array be{B{0xCD}, B{0xEF}};
    EXPECT_EQ(read_u16_le(le), 0xCDEFU);
    EXPECT_EQ(read_u16_be(be), 0xCDEFU);
    std::array<B, 2> out{};
    write_u16_le(out, 0xCDEF);
    EXPECT_EQ(out, le);
    write_u16_be(out, 0xCDEF);
    EXPECT_EQ(out, be);
}

TEST(ByteCodecTest, U32WireOrder) {
    constexpr std::array le{B{0xEF}, B{0xCD}, B{0xAB}, B{0x89}};
    constexpr std::array be{B{0x89}, B{0xAB}, B{0xCD}, B{0xEF}};
    EXPECT_EQ(read_u32_le(le), 0x89ABCDEFU);
    EXPECT_EQ(read_u32_be(be), 0x89ABCDEFU);
    std::array<B, 4> out{};
    write_u32_le(out, 0x89ABCDEFU);
    EXPECT_EQ(out, le);
    write_u32_be(out, 0x89ABCDEFU);
    EXPECT_EQ(out, be);
}

TEST(ByteCodecTest, U64WireOrder) {
    constexpr std::array le{B{0x10}, B{0x32}, B{0x54}, B{0x76}, B{0x98}, B{0xBA}, B{0xDC}, B{0xFE}};
    constexpr std::array be{B{0xFE}, B{0xDC}, B{0xBA}, B{0x98}, B{0x76}, B{0x54}, B{0x32}, B{0x10}};
    constexpr auto value = 0xFEDCBA9876543210ULL;
    EXPECT_EQ(read_u64_le(le), value);
    EXPECT_EQ(read_u64_be(be), value);
    std::array<B, 8> out{};
    write_u64_le(out, value);
    EXPECT_EQ(out, le);
    write_u64_be(out, value);
    EXPECT_EQ(out, be);
}

TEST(Crc16ModbusTest, StandardVectorAndEmptyInput) {
    constexpr std::string_view digits = "123456789";
    EXPECT_EQ(crc16_modbus(std::as_bytes(std::span{digits})), 0x4B37U);
    EXPECT_EQ(crc16_modbus({}), 0xFFFFU);
}

TEST(Crc16ModbusTest, ContinuesFromEverySplitIncludingEmptyChunks) {
    constexpr std::string_view digits = "123456789";
    const auto bytes = std::as_bytes(std::span{digits});
    const auto whole = crc16_modbus(bytes);
    for (std::size_t i = 0; i <= bytes.size(); ++i) {
        const auto init = crc16_modbus(bytes.first(i));
        EXPECT_EQ(crc16_modbus(bytes.subspan(i), init), whole) << i;
    }
}

BinarySensorFrame make_frame(std::uint16_t sequence, std::uint16_t length) {
    BinarySensorFrame frame{};
    frame.msg_type = 0x82;
    frame.sequence = sequence;
    frame.device_timestamp_ns = 0xFEDCBA9876543210ULL;
    frame.payload_len = length;
    for (std::size_t i = 0; i < length; ++i) {
        frame.payload[i] = static_cast<B>(i);
    }
    if (length == 4) {
        frame.payload = {B{0x11}, B{0xAA}, B{0x55}, B{0x22}};
    }
    return frame;
}

BinarySensorFrame sentinel() {
    BinarySensorFrame frame{0x77, 0x7777, 0x7777777777777777ULL, 77, {}};
    frame.payload.fill(B{0x77});
    return frame;
}

void expect_frame(const BinarySensorFrame& actual, const BinarySensorFrame& expected) {
    EXPECT_EQ(actual.msg_type, expected.msg_type);
    EXPECT_EQ(actual.sequence, expected.sequence);
    EXPECT_EQ(actual.device_timestamp_ns, expected.device_timestamp_ns);
    EXPECT_EQ(actual.payload_len, expected.payload_len);
    // 比较整个数组，既检查成功时清零尾部，也检查失败时保留全部哨兵。
    EXPECT_EQ(actual.payload, expected.payload);
}

Bytes encode(const BinarySensorFrame& frame) {
    Bytes wire(18U + frame.payload_len);
    std::size_t size = 0;
    EXPECT_EQ(encode_binary_sensor_frame(frame, wire, size), CodecStatus::Ok);
    EXPECT_EQ(size, wire.size());
    return wire;
}

void expect_wire(const BinarySensorFrame& frame, std::array<B, 2> length_le,
                 std::array<B, 2> crc_le) {
    // 版本固定为 1。CRC 用独立逐位算法预先算出，覆盖 Magic 到载荷末尾。
    Bytes expected{B{0xAA}, B{0x55}, B{1}, B{0x82}, B{0xEF}, B{0xCD},
                   B{0x10}, B{0x32}, B{0x54}, B{0x76}, B{0x98}, B{0xBA}, B{0xDC}, B{0xFE},
                   length_le[0], length_le[1]};
    expected.insert(expected.end(), frame.payload.begin(), frame.payload.begin() + frame.payload_len);
    expected.insert(expected.end(), crc_le.begin(), crc_le.end());
    EXPECT_EQ(encode(frame), expected);
    auto out = sentinel();
    ASSERT_EQ(decode_binary_sensor_frame(expected, out), CodecStatus::Ok);
    expect_frame(out, frame);
}

TEST(BinarySensorCodecTest, EmptyPayloadUses18Bytes) {
    expect_wire(make_frame(0xCDEF, 0), {B{0}, B{0}}, {B{0xBC}, B{0x48}});
}

TEST(BinarySensorCodecTest, EmbeddedMagicIsPayloadData) {
    expect_wire(make_frame(0xCDEF, 4), {B{4}, B{0}}, {B{0x3E}, B{0x57}});
}

TEST(BinarySensorCodecTest, MaximumPayloadUses274Bytes) {
    expect_wire(make_frame(0xCDEF, 256), {B{0}, B{1}}, {B{0x03}, B{0xDD}});
}

TEST(BinarySensorCodecTest, OversizedPayloadClearsEncodedSize) {
    auto frame = make_frame(1, 256);
    frame.payload_len = 257;
    std::array<B, 275> out{};
    std::size_t size = 99;
    EXPECT_EQ(encode_binary_sensor_frame(frame, out, size), CodecStatus::PayloadTooLarge);
    EXPECT_EQ(size, 0U);
}

TEST(BinarySensorCodecTest, OneByteShortBufferClearsEncodedSize) {
    std::array<B, 21> out{};
    std::size_t size = 99;
    EXPECT_EQ(encode_binary_sensor_frame(make_frame(1, 4), out, size), CodecStatus::BufferTooSmall);
    EXPECT_EQ(size, 0U);
}

void expect_rejected(std::span<const B> wire, CodecStatus status) {
    auto out = sentinel();
    EXPECT_EQ(decode_binary_sensor_frame(wire, out), status);
    expect_frame(out, sentinel());
}

TEST(BinarySensorCodecTest, RejectsEveryLengthBelowMinimum) {
    const auto wire = encode(make_frame(1, 0));
    for (std::size_t n = 0; n < 18; ++n) {
        SCOPED_TRACE(n);
        expect_rejected(std::span{wire}.first(n), CodecStatus::InvalidLength);
    }
}

TEST(BinarySensorCodecTest, RejectsEitherWrongMagicByte) {
    for (auto index : {0, 1}) {
        auto wire = encode(make_frame(1, 4));
        wire[index] ^= B{1};
        expect_rejected(wire, CodecStatus::InvalidMagic);
    }
}

TEST(BinarySensorCodecTest, RejectsInvalidVersion) {
    auto wire = encode(make_frame(1, 4));
    wire[2] = B{2};
    expect_rejected(wire, CodecStatus::InvalidVersion);
}

TEST(BinarySensorCodecTest, RejectsDeclaredPayloadOver256) {
    auto wire = encode(make_frame(1, 256));
    wire[14] = B{1};  // 01 01 表示 257，优先报告超限。
    expect_rejected(wire, CodecStatus::PayloadTooLarge);
}

TEST(BinarySensorCodecTest, RequiresExactlyOneDatagramFrame) {
    auto wire = encode(make_frame(1, 4));
    expect_rejected(std::span{wire}.first(wire.size() - 1), CodecStatus::InvalidLength);
    wire.push_back(B{0});
    expect_rejected(wire, CodecStatus::InvalidLength);
}

TEST(BinarySensorCodecTest, RejectsCorruptedCrc) {
    auto wire = encode(make_frame(1, 4));
    wire.back() ^= B{1};
    expect_rejected(wire, CodecStatus::CrcMismatch);
}

void append(Bytes& stream, const Bytes& wire) {
    stream.insert(stream.end(), wire.begin(), wire.end());
}

TEST(BinarySensorStreamTest, SingleByteFeedsPreserveSplitMagicAfterNoise) {
    BinarySensorStreamParser parser;
    const Bytes noise{B{0}, B{0x55}, B{0xFF}};
    auto out = sentinel();
    for (const auto byte : noise) {
        ASSERT_EQ(parser.feed({&byte, 1}), 1U);
        ASSERT_EQ(parser.try_parse(out), ParseStatus::NeedMoreData);
    }
    // 帧间不插入分隔符，每收到一个字节都尝试解析。
    for (const auto& frame : {make_frame(1, 4), make_frame(2, 0), make_frame(3, 256)}) {
        const auto wire = encode(frame);
        for (std::size_t i = 0; i < wire.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(parser.feed(std::span{wire}.subspan(i, 1)), 1U);
            if (i + 1 < wire.size()) {
                ASSERT_EQ(parser.try_parse(out), ParseStatus::NeedMoreData);
                EXPECT_EQ(parser.buffered_bytes(), i + 1);  // 首字节 AA 必须保留。
            } else {
                ASSERT_EQ(parser.try_parse(out), ParseStatus::FrameReady);
                expect_frame(out, frame);
            }
        }
    }
    EXPECT_EQ(parser.buffered_bytes(), 0U);
    EXPECT_EQ(parser.metrics().discarded_bytes, noise.size());
    EXPECT_EQ(parser.metrics().frames_ok, 3U);
}

TEST(BinarySensorStreamTest, DrainsOversizedBatchAndResumesAtAcceptedOffset) {
    // 前三帧共 751B，首轮满缓冲恰好留下第 4 帧的前 273B，压到最小可写边界。
    const std::array frames{make_frame(1, 256), make_frame(2, 256), make_frame(3, 185),
                            make_frame(4, 256), make_frame(5, 256), make_frame(6, 256),
                            make_frame(7, 256), make_frame(8, 256)};
    Bytes stream;
    for (const auto& frame : frames) {
        append(stream, encode(frame));
    }
    ASSERT_GT(stream.size(), 1600U);
    BinarySensorStreamParser parser;
    BinarySensorFrame out{};
    std::size_t parsed = 0;
    std::span<const B> remaining{stream};
    while (!remaining.empty()) {
        const auto accepted = parser.feed(remaining);
        ASSERT_GT(accepted, 0U);  // 零进展立即失败，避免续喂死循环。
        ASSERT_LE(accepted, remaining.size());
        ASSERT_LE(parser.buffered_bytes(), 1024U);
        remaining = remaining.subspan(accepted);
        for (;;) {
            const auto status = parser.try_parse(out);
            ASSERT_LE(parser.buffered_bytes(), 1024U);
            if (status == ParseStatus::NeedMoreData) {
                break;
            }
            ASSERT_EQ(status, ParseStatus::FrameReady);
            ASSERT_LT(parsed, frames.size());
            expect_frame(out, frames[parsed++]);
        }
        EXPECT_GE(parser.writable_bytes(), 751U);
        EXPECT_EQ(parser.writable_bytes() + parser.buffered_bytes(), 1024U);
    }
    EXPECT_EQ(parsed, frames.size());
    EXPECT_EQ(parser.metrics().frames_ok, frames.size());
    EXPECT_EQ(parser.metrics().discarded_bytes, 0U);
    EXPECT_EQ(parser.buffered_bytes(), 0U);
}

TEST(BinarySensorStreamTest, OverlappingMagicKeepsSecondAA) {
    const auto frame = make_frame(2, 4);
    Bytes stream{B{0xAA}};
    append(stream, encode(frame));
    BinarySensorStreamParser parser;
    BinarySensorFrame out{};
    ASSERT_EQ(parser.feed(stream), stream.size());
    ASSERT_EQ(parser.try_parse(out), ParseStatus::FrameReady);
    expect_frame(out, frame);
    EXPECT_EQ(parser.metrics().discarded_bytes, 1U);
    EXPECT_EQ(parser.metrics().header_errors, 0U);
}

TEST(BinarySensorStreamTest, InvalidVersionAndLengthSlideOneByteEach) {
    auto bad_length = encode(make_frame(1, 0));
    bad_length.resize(16);
    bad_length[14] = B{0x2C};
    bad_length[15] = B{1};  // 300B
    const auto frame = make_frame(2, 4);
    BinarySensorStreamParser parser;
    for (auto stream : {Bytes{B{0xAA}, B{0x55}, B{2}}, bad_length}) {
        const auto before = parser.metrics();
        const auto header_size = stream.size();
        append(stream, encode(frame));
        auto out = sentinel();
        ASSERT_EQ(parser.feed(stream), stream.size());
        ASSERT_EQ(parser.try_parse(out), ParseStatus::InvalidHeader);
        expect_frame(out, sentinel());
        EXPECT_EQ(parser.buffered_bytes(), stream.size() - 1);
        EXPECT_EQ(parser.metrics().header_errors, before.header_errors + 1);
        EXPECT_EQ(parser.metrics().discarded_bytes, before.discarded_bytes + 1);
        ASSERT_EQ(parser.try_parse(out), ParseStatus::FrameReady);
        expect_frame(out, frame);
        EXPECT_EQ(parser.metrics().discarded_bytes, before.discarded_bytes + header_size);
        EXPECT_EQ(parser.buffered_bytes(), 0U);
    }
    EXPECT_EQ(parser.metrics().header_errors, 2U);
    EXPECT_EQ(parser.metrics().crc_errors, 0U);
}

void expect_crc_recovery(BinarySensorStreamParser& parser, const BinarySensorFrame& next,
                         std::size_t bad_size) {
    const auto buffered = parser.buffered_bytes();
    auto out = sentinel();
    ASSERT_EQ(parser.try_parse(out), ParseStatus::CrcMismatch);
    expect_frame(out, sentinel());
    EXPECT_EQ(parser.metrics().crc_errors, 1U);
    EXPECT_EQ(parser.metrics().discarded_bytes, 1U);
    EXPECT_EQ(parser.buffered_bytes(), buffered - 1);
    ASSERT_EQ(parser.try_parse(out), ParseStatus::FrameReady);
    expect_frame(out, next);
    EXPECT_EQ(parser.metrics().discarded_bytes, bad_size);
    EXPECT_EQ(parser.metrics().frames_ok, 1U);
    EXPECT_EQ(parser.buffered_bytes(), 0U);
    EXPECT_EQ(parser.try_parse(out), ParseStatus::NeedMoreData);
}

TEST(BinarySensorStreamTest, SingleBitCrcErrorPreservesFollowingFrame) {
    auto stream = encode(make_frame(1, 0));
    stream.back() ^= B{1};
    const auto bad_size = stream.size();
    const auto second = make_frame(2, 4);
    append(stream, encode(second));
    BinarySensorStreamParser parser;
    ASSERT_EQ(parser.feed(stream), stream.size());
    expect_crc_recovery(parser, second, bad_size);
}

Bytes inflated_length_frame() {
    auto wire = encode(make_frame(1, 0));
    wire[14] ^= B{8};  // 长度从 0 变为 8，按声明整帧跳过会吞掉 F2 前 8B。
    return wire;
}

TEST(BinarySensorStreamTest, InflatedLengthWaitsThenRecoversFollowingFrame) {
    BinarySensorStreamParser parser;
    const auto first = inflated_length_frame();
    auto out = sentinel();
    ASSERT_EQ(parser.feed(first), first.size());
    ASSERT_EQ(parser.try_parse(out), ParseStatus::NeedMoreData);
    expect_frame(out, sentinel());
    EXPECT_EQ(parser.buffered_bytes(), first.size());
    EXPECT_EQ(parser.metrics().crc_errors, 0U);
    const auto second = make_frame(2, 4);
    const auto wire = encode(second);
    ASSERT_EQ(parser.feed(wire), wire.size());
    expect_crc_recovery(parser, second, first.size());
}

TEST(BinarySensorStreamTest, ResetAfterSilencePreservesAllCountersAndAcceptsNewSession) {
    // 让每项指标都有历史值，避免清零后仍与初值相等。
    Bytes history{B{0xAA}, B{0x55}, B{2}};
    append(history, encode(make_frame(10, 0)));
    history.back() ^= B{1};
    append(history, encode(make_frame(11, 0)));
    BinarySensorStreamParser parser;
    BinarySensorFrame out{};
    ASSERT_EQ(parser.feed(history), history.size());
    ASSERT_EQ(parser.try_parse(out), ParseStatus::InvalidHeader);
    ASSERT_EQ(parser.try_parse(out), ParseStatus::CrcMismatch);
    ASSERT_EQ(parser.try_parse(out), ParseStatus::FrameReady);
    const auto before = parser.metrics();
    ASSERT_EQ(before.frames_ok, 1U);
    ASSERT_EQ(before.header_errors, 1U);
    ASSERT_EQ(before.crc_errors, 1U);
    ASSERT_EQ(before.discarded_bytes, 21U);

    const auto first = inflated_length_frame();
    ASSERT_EQ(parser.feed(first), first.size());
    ASSERT_EQ(parser.try_parse(out), ParseStatus::NeedMoreData);
    ASSERT_EQ(parser.try_parse(out), ParseStatus::NeedMoreData);
    EXPECT_EQ(parser.buffered_bytes(), first.size());
    parser.reset();
    EXPECT_EQ(parser.buffered_bytes(), 0U);
    EXPECT_EQ(parser.writable_bytes(), 1024U);
    EXPECT_EQ(parser.metrics().frames_ok, before.frames_ok);
    EXPECT_EQ(parser.metrics().header_errors, before.header_errors);
    EXPECT_EQ(parser.metrics().crc_errors, before.crc_errors);
    EXPECT_EQ(parser.metrics().discarded_bytes, before.discarded_bytes);

    const auto third = make_frame(3, 4);
    const auto wire = encode(third);
    ASSERT_EQ(parser.feed(wire), wire.size());
    ASSERT_EQ(parser.try_parse(out), ParseStatus::FrameReady);
    expect_frame(out, third);
    EXPECT_EQ(parser.metrics().frames_ok, before.frames_ok + 1);
}

}  // namespace
}  // namespace roboedge
