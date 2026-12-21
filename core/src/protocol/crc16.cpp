#include "roboedge/protocol/crc16.hpp"

#include <array>

namespace roboedge {
namespace {

constexpr auto kCrcTable = [] {
    std::array<std::uint16_t, 256> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        auto crc = static_cast<std::uint16_t>(i);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xA001U : 0U);
        }
        table[i] = crc;
    }
    return table;
}();

}  // namespace

std::uint16_t crc16_modbus(std::span<const std::byte> data, std::uint16_t init) noexcept {
    auto crc = init;
    for (const auto byte : data) {
        const auto index = (crc ^ std::to_integer<unsigned>(byte)) & 0xFFU;
        crc = (crc >> 8) ^ kCrcTable[index];
    }
    return crc;
}

}  // namespace roboedge
