#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdint>

namespace roboedge {

enum class IoStatus : std::uint8_t {
    Ok,
    WouldBlock,
    Interrupted,
    Disconnected,
    Truncated,
    InvalidArgument,
    Error,
};

struct IoResult {
    IoStatus status{IoStatus::Ok};
    std::size_t bytes_transferred{0};
    int sys_errno{0};  // 仅系统调用失败时保留 errno，参数或状态错误不读取环境中的旧值。
    std::size_t datagram_size{0};  // 截断时仍保留原始长度，字节流不使用此字段。

    static constexpr IoResult from_errno(int error) noexcept {
        if (error == EAGAIN || error == EWOULDBLOCK) {
            return {IoStatus::WouldBlock, 0, error};
        }
        return {error == EINTR ? IoStatus::Interrupted : IoStatus::Error, 0, error};
    }

    static constexpr IoResult from_datagram(std::size_t size, std::size_t capacity) noexcept {
        if (size > capacity) {
            return {IoStatus::Truncated, capacity, 0, size};
        }
        return {IoStatus::Ok, size, 0, size};
    }
};

}  // namespace roboedge
