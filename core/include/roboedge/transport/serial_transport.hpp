#pragma once

#include "roboedge/base/io_result.hpp"
#include "roboedge/base/unique_fd.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace roboedge {

struct SerialConfig {
    std::string path;
    std::uint32_t baud_rate{115200};
};

class SerialTransport {
public:
    SerialTransport() noexcept = default;
    SerialTransport(const SerialTransport&) = delete;
    SerialTransport& operator=(const SerialTransport&) = delete;
    SerialTransport(SerialTransport&&) noexcept = default;
    SerialTransport& operator=(SerialTransport&&) noexcept = default;

    // 以非阻塞原始 8N1（VMIN=1, VTIME=0）打开并按掩码回读校验；已打开时重复调用返回 InvalidArgument。
    [[nodiscard]] IoResult open(const SerialConfig& config) noexcept;
    // 幂等关闭；重复调用为安全无操作。
    void close() noexcept { fd_.reset(); }

    // 非阻塞字节流读：空 buffer 返回 Ok(0)；读空返回 WouldBlock；挂断或设备移除归一化为 Disconnected。
    [[nodiscard]] IoResult read(std::span<std::byte> buffer) noexcept;
    // 非阻塞字节流写：空 buffer 返回 Ok(0)；非空返回 0 字节视为 Error 防止上层死循环重试。
    [[nodiscard]] IoResult write(std::span<const std::byte> data) noexcept;

    [[nodiscard]] bool is_open() const noexcept { return fd_.valid(); }
    // 仅借用，调用者不得关闭该 fd 或跨线程修改串口配置。
    [[nodiscard]] int native_handle() const noexcept { return fd_.get(); }

private:
    UniqueFd fd_;
};

}  // namespace roboedge
