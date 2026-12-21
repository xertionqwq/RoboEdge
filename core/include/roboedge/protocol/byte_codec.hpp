#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace roboedge {

// 固定宽度由调用方在切片前保证。只访问单字节，高半部先拓宽再左移。
[[nodiscard]] constexpr std::uint16_t read_u16_le(std::span<const std::byte, 2> in) noexcept {
    return std::to_integer<unsigned>(in[0]) | (std::to_integer<unsigned>(in[1]) << 8);
}

[[nodiscard]] constexpr std::uint16_t read_u16_be(std::span<const std::byte, 2> in) noexcept {
    return (std::to_integer<unsigned>(in[0]) << 8) | std::to_integer<unsigned>(in[1]);
}

[[nodiscard]] constexpr std::uint32_t read_u32_le(std::span<const std::byte, 4> in) noexcept {
    return read_u16_le(in.first<2>()) | (std::uint32_t{read_u16_le(in.last<2>())} << 16);
}

[[nodiscard]] constexpr std::uint32_t read_u32_be(std::span<const std::byte, 4> in) noexcept {
    return (std::uint32_t{read_u16_be(in.first<2>())} << 16) | read_u16_be(in.last<2>());
}

[[nodiscard]] constexpr std::uint64_t read_u64_le(std::span<const std::byte, 8> in) noexcept {
    return read_u32_le(in.first<4>()) | (std::uint64_t{read_u32_le(in.last<4>())} << 32);
}

[[nodiscard]] constexpr std::uint64_t read_u64_be(std::span<const std::byte, 8> in) noexcept {
    return (std::uint64_t{read_u32_be(in.first<4>())} << 32) | read_u32_be(in.last<4>());
}

constexpr void write_u16_le(std::span<std::byte, 2> out, std::uint16_t value) noexcept {
    out[0] = static_cast<std::byte>(value & 0xFFU);
    out[1] = static_cast<std::byte>(value >> 8);
}

constexpr void write_u16_be(std::span<std::byte, 2> out, std::uint16_t value) noexcept {
    out[0] = static_cast<std::byte>(value >> 8);
    out[1] = static_cast<std::byte>(value & 0xFFU);
}

constexpr void write_u32_le(std::span<std::byte, 4> out, std::uint32_t value) noexcept {
    write_u16_le(out.first<2>(), static_cast<std::uint16_t>(value));
    write_u16_le(out.last<2>(), static_cast<std::uint16_t>(value >> 16));
}

constexpr void write_u32_be(std::span<std::byte, 4> out, std::uint32_t value) noexcept {
    write_u16_be(out.first<2>(), static_cast<std::uint16_t>(value >> 16));
    write_u16_be(out.last<2>(), static_cast<std::uint16_t>(value));
}

constexpr void write_u64_le(std::span<std::byte, 8> out, std::uint64_t value) noexcept {
    write_u32_le(out.first<4>(), static_cast<std::uint32_t>(value));
    write_u32_le(out.last<4>(), static_cast<std::uint32_t>(value >> 32));
}

constexpr void write_u64_be(std::span<std::byte, 8> out, std::uint64_t value) noexcept {
    write_u32_be(out.first<4>(), static_cast<std::uint32_t>(value >> 32));
    write_u32_be(out.last<4>(), static_cast<std::uint32_t>(value));
}

}  // namespace roboedge
