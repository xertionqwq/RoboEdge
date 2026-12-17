#pragma once

#include "roboedge/base/io_result.hpp"
#include "roboedge/base/unique_fd.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace roboedge {

struct UdpEndpoint {
    std::array<std::uint8_t, 4> ipv4{};  // 按网络顺序存放四个字节。
    std::uint16_t port{0};              // 主机字节序，绑定时 0 表示由内核分配。

    bool operator==(const UdpEndpoint&) const = default;
};

[[nodiscard]] bool parse_ipv4(std::string_view text, std::array<std::uint8_t, 4>& ipv4) noexcept;
[[nodiscard]] std::string format_ipv4(std::array<std::uint8_t, 4> ipv4);

struct UdpRecvResult {
    IoStatus status{IoStatus::Ok};
    std::size_t bytes_copied{0};
    std::size_t datagram_size{0};  // 截断时仍为整包长度，访问缓冲区以 bytes_copied 为限。
    int sys_errno{0};
    UdpEndpoint peer{};  // 仅 Ok 和 Truncated 时有效。
};

class UdpTransport {
public:
    UdpTransport() noexcept = default;
    UdpTransport(const UdpTransport&) = delete;
    UdpTransport& operator=(const UdpTransport&) = delete;
    UdpTransport(UdpTransport&&) noexcept = default;
    UdpTransport& operator=(UdpTransport&&) noexcept = default;

    // 创建非阻塞 IPv4 UDP 套接字并绑定本地端点（支持端口 0 临时分配）；重复打开返回 InvalidArgument。
    [[nodiscard]] IoResult open(std::string_view ipv4, std::uint16_t port) noexcept;
    [[nodiscard]] IoResult open(const UdpEndpoint& local) noexcept;
    // 幂等关闭并清空本地端点缓存，避免关闭后残留旧端口状态。
    void close() noexcept {
        fd_.reset();
        local_ = {};
    }

    // 每次最多消费一个数据报（含空 buffer）；通过 MSG_TRUNC 显式报告 Truncated 及真实报长，0 字节报文合法。
    [[nodiscard]] UdpRecvResult recv(std::span<std::byte> buffer) noexcept;
    // 非阻塞定点发送单条 UDP 数据报（含 0 字节），不触发堆分配。
    [[nodiscard]] IoResult send_to(std::span<const std::byte> data, const UdpEndpoint& peer) noexcept;

    [[nodiscard]] bool is_open() const noexcept { return fd_.valid(); }
    // 仅借用，调用者不得关闭该 fd。
    [[nodiscard]] int native_handle() const noexcept { return fd_.get(); }
    [[nodiscard]] UdpEndpoint local_endpoint() const noexcept {
        return is_open() ? local_ : UdpEndpoint{};
    }

private:
    UniqueFd fd_;
    UdpEndpoint local_{};
};

}  // namespace roboedge
