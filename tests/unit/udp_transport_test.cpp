#include "roboedge/transport/udp_transport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <iterator>
#include <poll.h>
#include <sys/socket.h>
#include <type_traits>
#include <utility>

namespace roboedge {
namespace {

static_assert(std::is_trivially_copyable_v<UdpEndpoint>);
static_assert(std::is_trivially_copyable_v<UdpRecvResult>);
static_assert(!std::is_copy_constructible_v<UdpTransport>);
static_assert(!std::is_copy_assignable_v<UdpTransport>);
static_assert(std::is_nothrow_move_constructible_v<UdpTransport>);
static_assert(std::is_nothrow_move_assignable_v<UdpTransport>);

constexpr UdpEndpoint loopback{{127, 0, 0, 1}, 0};

auto open_fd_count() {
    // 两次遍历均包含目录自身的 fd，只比较单线程测试中的增量。
    using Iterator = std::filesystem::directory_iterator;
    return std::distance(Iterator{"/proc/self/fd"}, Iterator{});
}

void expect_result(IoResult result, IoStatus status, int error = 0, std::size_t bytes = 0) {
    EXPECT_EQ(result.status, status);
    EXPECT_EQ(result.sys_errno, error);
    EXPECT_EQ(result.bytes_transferred, bytes);
}

void expect_recv_error(UdpRecvResult result, IoStatus status, int error) {
    EXPECT_EQ(result.status, status);
    EXPECT_EQ(result.sys_errno, error);
    EXPECT_EQ(result.bytes_copied, 0U);
    EXPECT_EQ(result.datagram_size, 0U);
}

void expect_inactive(UdpTransport& udp) {
    EXPECT_FALSE(udp.is_open());
    EXPECT_EQ(udp.native_handle(), -1);
    EXPECT_EQ(udp.local_endpoint(), UdpEndpoint{});
    const UdpEndpoint peer{loopback.ipv4, 12345};
    std::array<std::byte, 1> data{};
    expect_recv_error(udp.recv(data), IoStatus::InvalidArgument, 0);
    expect_recv_error(udp.recv({}), IoStatus::InvalidArgument, 0);
    expect_result(udp.send_to(data, peer), IoStatus::InvalidArgument);
    expect_result(udp.send_to({}, peer), IoStatus::InvalidArgument);
}

TEST(UdpEndpointTest, ParsesExactViewAndFormatsNetworkOrderOctets) {
    std::array<std::uint8_t, 4> ipv4{};
    constexpr std::string_view text{"192.0.2.255:123"};
    ASSERT_TRUE(parse_ipv4(text.substr(0, text.find(':')), ipv4));
    EXPECT_EQ(ipv4, (std::array<std::uint8_t, 4>{192, 0, 2, 255}));
    EXPECT_EQ(format_ipv4(ipv4), "192.0.2.255");
    ASSERT_TRUE(parse_ipv4("255.255.255.255", ipv4));
    EXPECT_EQ(format_ipv4(ipv4), "255.255.255.255");
}

TEST(UdpTransportTest, BindsNonblockingCloseOnExecSocketAndCachesAssignedPort) {
    UdpTransport udp;
    ASSERT_EQ(udp.open("127.0.0.1", 0).status, IoStatus::Ok);
    ASSERT_TRUE(udp.is_open());
    const int fd = udp.native_handle();
    const int flags = ::fcntl(fd, F_GETFL);
    const int fd_flags = ::fcntl(fd, F_GETFD);
    ASSERT_GE(flags, 0);
    ASSERT_GE(fd_flags, 0);
    EXPECT_NE(flags & O_NONBLOCK, 0);
    EXPECT_NE(fd_flags & FD_CLOEXEC, 0);

    // 独立从内核核对端口，防止收发两端相同的字节序错误互相抵消。
    sockaddr_in addr{};
    socklen_t length = sizeof(addr);
    ASSERT_EQ(::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &length), 0);
    EXPECT_EQ(addr.sin_family, AF_INET);
    EXPECT_EQ(ntohl(addr.sin_addr.s_addr), INADDR_LOOPBACK);
    const auto local = udp.local_endpoint();
    EXPECT_EQ(local.ipv4, loopback.ipv4);
    EXPECT_GT(local.port, 0);
    EXPECT_EQ(local.port, ntohs(addr.sin_port));
}

TEST(UdpTransportTest, RejectsInvalidAddressesAndBusyPortWithoutLeaks) {
    UdpTransport owner;
    ASSERT_EQ(owner.open(loopback).status, IoStatus::Ok);
    UdpTransport udp;
    const auto before = open_fd_count();
    using namespace std::string_view_literals;
    for (auto text : {""sv, "127.0.0.256"sv, "127.0.0.1\0x"sv, "255.255.255.2550"sv}) {
        SCOPED_TRACE(text);
        expect_result(udp.open(text, 0), IoStatus::InvalidArgument);
        EXPECT_EQ(open_fd_count(), before);
        expect_inactive(udp);
    }
    const auto local = owner.local_endpoint();
    expect_result(udp.open(local), IoStatus::Error, EADDRINUSE);
    EXPECT_EQ(open_fd_count(), before);
    expect_inactive(udp);
    owner.close();
    ASSERT_EQ(udp.open(local).status, IoStatus::Ok);
    EXPECT_EQ(udp.local_endpoint(), local);
}

TEST(UdpTransportTest, TransfersOwnershipAndClosesOnlyOnce) {
    UdpTransport udp;
    expect_inactive(udp);
    ASSERT_EQ(udp.open(loopback).status, IoStatus::Ok);
    const auto local = udp.local_endpoint();
    const int fd = udp.native_handle();
    UdpTransport moved{std::move(udp)};
    expect_inactive(udp);
    udp.close();
    EXPECT_EQ(moved.native_handle(), fd);
    EXPECT_EQ(moved.local_endpoint(), local);

    UdpTransport target;
    ASSERT_EQ(target.open(loopback).status, IoStatus::Ok);
    const int old_fd = target.native_handle();
    target = std::move(moved);
    expect_inactive(moved);
    moved.close();
    EXPECT_EQ(::fcntl(old_fd, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);
    ASSERT_EQ(target.native_handle(), fd);
    EXPECT_EQ(target.local_endpoint(), local);
    expect_recv_error(target.recv({}), IoStatus::WouldBlock, EAGAIN);
    target.close();
    ASSERT_EQ(::fcntl(fd, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);
    target.close();
    expect_inactive(target);
}

class UdpLoopbackTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(sender.open(loopback).status, IoStatus::Ok);
        ASSERT_EQ(receiver.open(loopback).status, IoStatus::Ok);
    }

    void send_packet(std::span<const std::byte> data) {
        expect_result(sender.send_to(data, receiver.local_endpoint()), IoStatus::Ok, 0, data.size());
    }

    void expect_packet(std::span<std::byte> buffer, std::span<const std::byte> payload,
                       IoStatus status = IoStatus::Ok) {
        pollfd ready{receiver.native_handle(), POLLIN, 0};
        ASSERT_EQ(::poll(&ready, 1, 1000), 1);
        ASSERT_NE(ready.revents & POLLIN, 0);
        const auto result = receiver.recv(buffer);
        EXPECT_EQ(result.status, status);
        EXPECT_EQ(result.sys_errno, 0);
        EXPECT_EQ(result.peer, sender.local_endpoint());
        EXPECT_EQ(result.datagram_size, payload.size());
        const auto copied = std::min(buffer.size(), payload.size());
        EXPECT_EQ(result.bytes_copied, copied);
        EXPECT_TRUE(std::ranges::equal(buffer.first(copied), payload.first(copied)));
    }

    void expect_drained() {
        std::array<std::byte, 1> buffer{};
        expect_recv_error(receiver.recv(buffer), IoStatus::WouldBlock, EAGAIN);
        expect_recv_error(receiver.recv({}), IoStatus::WouldBlock, EAGAIN);
    }

    UdpTransport sender;
    UdpTransport receiver;
};

TEST_F(UdpLoopbackTest, ReopenPreservesSocketAndQueuedDatagramWithoutLeaks) {
    const auto local = receiver.local_endpoint();
    const int fd = receiver.native_handle();
    const std::array payload{std::byte{0x5a}};
    send_packet(payload);
    const auto before = open_fd_count();
    expect_result(receiver.open("127.0.0.1", 0), IoStatus::InvalidArgument);
    EXPECT_EQ(open_fd_count(), before);
    ASSERT_EQ(receiver.native_handle(), fd);
    EXPECT_EQ(receiver.local_endpoint(), local);
    std::array<std::byte, 1> buffer{};
    expect_packet(buffer, payload);
}

TEST_F(UdpLoopbackTest, DeliversThreeDistinctDatagramsInOrderThenWouldBlock) {
    const std::array first{std::byte{0xff}};
    const std::array second{std::byte{0x11}, std::byte{0}, std::byte{0x33}};
    std::array<std::byte, 16> third{};
    third.fill(std::byte{0x7e});
    send_packet(first);
    send_packet(second);
    send_packet(third);
    std::array<std::byte, 16> buffer{};
    expect_packet(buffer, first);
    expect_packet(buffer, second);
    expect_packet(buffer, third);
    expect_drained();
}

TEST_F(UdpLoopbackTest, SendsSixteenBytesAndEmptyDatagramsToSamePeer) {
    std::array<std::byte, 16> payload{};
    payload.fill(std::byte{0xab});
    send_packet(payload);
    send_packet({});
    send_packet({});
    std::array<std::byte, 16> buffer{};
    expect_packet(buffer, payload);
    expect_packet(buffer, {});
    expect_packet({}, {});
    expect_drained();
}

TEST_F(UdpLoopbackTest, TruncationConsumesExactlyOnePacketEvenWithEmptyBuffer) {
    std::array<std::byte, 128> large{};
    for (std::size_t i = 0; i < large.size(); ++i) {
        large[i] = static_cast<std::byte>(i);
    }
    const auto small = std::span{large}.first<16>();
    const std::array marker{std::byte{0xfe}};
    // 截断后应直接读到标记包，既不能留下尾部，也不能多消费一包。
    send_packet(large);
    send_packet(marker);
    send_packet(small);
    send_packet(marker);
    std::array<std::byte, 32> buffer{};
    expect_packet(buffer, large, IoStatus::Truncated);
    expect_packet(buffer, marker);
    expect_packet({}, small, IoStatus::Truncated);
    expect_packet(buffer, marker);
    expect_drained();
}

TEST_F(UdpLoopbackTest, DistinguishesInvalidDestinationFromKernelSendError) {
    expect_result(sender.send_to({}, loopback), IoStatus::InvalidArgument);
    // 超过 IPv4 数据报容量，内核应拒绝整包发送。
    std::array<std::byte, 65536> oversized{};
    expect_result(sender.send_to(oversized, receiver.local_endpoint()), IoStatus::Error, EMSGSIZE);
    expect_drained();
}

}  // namespace
}  // namespace roboedge
