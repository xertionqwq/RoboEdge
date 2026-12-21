#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace roboedge {

// 无最终异或，可将上一段的返回值直接作为下一段的初值。
[[nodiscard]] std::uint16_t crc16_modbus(std::span<const std::byte> data,
                                         std::uint16_t init = 0xFFFFU) noexcept;

}  // namespace roboedge
