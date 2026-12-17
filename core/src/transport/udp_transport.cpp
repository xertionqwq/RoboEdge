#include "roboedge/transport/udp_transport.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <utility>

namespace roboedge {
namespace {

sockaddr_in to_sockaddr(const UdpEndpoint& endpoint) noexcept {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(endpoint.port);
    std::memcpy(&addr.sin_addr.s_addr, endpoint.ipv4.data(), endpoint.ipv4.size());
    return addr;
}

UdpEndpoint from_sockaddr(const sockaddr_in& addr) noexcept {
    UdpEndpoint endpoint{};
    endpoint.port = ntohs(addr.sin_port);
    std::memcpy(endpoint.ipv4.data(), &addr.sin_addr.s_addr, endpoint.ipv4.size());
    return endpoint;
}

}  // namespace

bool parse_ipv4(std::string_view text, std::array<std::uint8_t, 4>& ipv4) noexcept {
    // string_view 可能没有终止符，也不能让嵌入的 NUL 隐藏非法后缀。
    char buffer[INET_ADDRSTRLEN]{};
    if (text.empty() || text.size() >= sizeof(buffer) || text.find('\0') != text.npos) {
        return false;
    }
    std::memcpy(buffer, text.data(), text.size());
    in_addr addr{};
    if (::inet_pton(AF_INET, buffer, &addr) != 1) {
        return false;
    }
    std::memcpy(ipv4.data(), &addr.s_addr, ipv4.size());
    return true;
}

std::string format_ipv4(std::array<std::uint8_t, 4> ipv4) {
    char buffer[INET_ADDRSTRLEN]{};
    in_addr addr{};
    std::memcpy(&addr.s_addr, ipv4.data(), ipv4.size());
    if (::inet_ntop(AF_INET, &addr, buffer, sizeof(buffer)) == nullptr) {
        return {};
    }
    return buffer;
}

IoResult UdpTransport::open(std::string_view ipv4, std::uint16_t port) noexcept {
    UdpEndpoint local{{}, port};
    if (!parse_ipv4(ipv4, local.ipv4)) {
        return {IoStatus::InvalidArgument};
    }
    return open(local);
}

IoResult UdpTransport::open(const UdpEndpoint& local) noexcept {
    if (is_open()) {
        return {IoStatus::InvalidArgument};
    }

    // 取得实际绑定端口后再转移所有权，任一步失败都由局部句柄回收。
    UniqueFd candidate{::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0)};
    if (!candidate.valid()) {
        return {IoStatus::Error, 0, errno};
    }
    auto addr = to_sockaddr(local);
    if (::bind(candidate.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
        return {IoStatus::Error, 0, errno};
    }
    socklen_t length = sizeof(addr);
    if (::getsockname(candidate.get(), reinterpret_cast<sockaddr*>(&addr), &length) < 0) {
        return {IoStatus::Error, 0, errno};
    }
    local_ = from_sockaddr(addr);
    fd_ = std::move(candidate);
    return {};
}

UdpRecvResult UdpTransport::recv(std::span<std::byte> buffer) noexcept {
    if (!is_open()) {
        return {IoStatus::InvalidArgument};
    }

    // 空缓冲也要消费一包。Linux 的 MSG_TRUNC 会返回完整报长，零长报文本身合法。
    std::byte dummy{};
    sockaddr_in src{};
    socklen_t length = sizeof(src);
    const auto n = ::recvfrom(fd_.get(), buffer.empty() ? &dummy : buffer.data(), buffer.size(),
                              MSG_TRUNC, reinterpret_cast<sockaddr*>(&src), &length);
    if (n < 0) {
        const auto error = IoResult::from_errno(errno);
        return {error.status, 0, 0, error.sys_errno};
    }
    const auto result = IoResult::from_datagram(static_cast<std::size_t>(n), buffer.size());
    return {result.status, result.bytes_transferred, result.datagram_size, 0, from_sockaddr(src)};
}

IoResult UdpTransport::send_to(std::span<const std::byte> data, const UdpEndpoint& peer) noexcept {
    if (!is_open() || peer.port == 0) {
        return {IoStatus::InvalidArgument};
    }

    const auto dst = to_sockaddr(peer);
    const std::byte dummy{};
    const auto n = ::sendto(fd_.get(), data.empty() ? &dummy : data.data(), data.size(),
                            MSG_NOSIGNAL, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
    if (n < 0) {
        return IoResult::from_errno(errno);
    }
    return {IoStatus::Ok, static_cast<std::size_t>(n)};
}

}  // namespace roboedge
