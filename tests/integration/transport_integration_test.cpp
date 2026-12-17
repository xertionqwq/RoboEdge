#include "roboedge/base/time.hpp"
#include "roboedge/base/unique_fd.hpp"
#include "roboedge/transport/serial_transport.hpp"
#include "roboedge/transport/udp_transport.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <iterator>
#include <latch>
#include <poll.h>
#include <span>
#include <thread>
#include <unistd.h>
#include <utility>

namespace roboedge {
namespace {

using Frame = std::array<std::byte, 8>;
constexpr std::size_t frame_size = Frame{}.size();
constexpr std::size_t frame_count = 8;
static_assert(frame_count - 1 <= frame_size);  // 最长 UDP 后缀不能超出一帧。
constexpr UdpEndpoint loopback{{127, 0, 0, 1}, 0};

constexpr Frame make_frame(std::size_t sequence) {
    return {std::byte{0x00}, std::byte{0x03}, std::byte{0x0D}, std::byte{0x0A},
            std::byte{0x11}, std::byte{0x13}, std::byte{0xFF}, static_cast<std::byte>(sequence)};
}

// 收发两侧共用绝对截止时间，短写、信号中断和重复就绪都不能重置超时预算。
int poll_until(std::span<pollfd> fds, std::int64_t deadline) {
    for (;;) {
        const auto remaining = deadline - monotonic_ns();
        if (remaining <= 0) return ETIMEDOUT;
        const int timeout_ms = static_cast<int>((remaining + 999'999) / 1'000'000);
        const int rc = ::poll(fds.data(), fds.size(), timeout_ms);
        if (rc < 0 && errno == EINTR) continue;
        if (rc < 0) return errno;
        if (rc == 0) return ETIMEDOUT;
        for (const auto& fd : fds) {
            if (fd.revents & POLLNVAL) return EBADF;
            if (fd.revents & (POLLERR | POLLHUP)) return EIO;
        }
        return 0;
    }
}

int wait_writable(int fd, std::int64_t deadline) {
    pollfd item{fd, POLLOUT, 0};
    return poll_until({&item, 1}, deadline);
}

int send_inputs(int master, UdpTransport& udp, UdpEndpoint target, std::int64_t deadline) {
    for (std::size_t seq = 0; seq < frame_count; ++seq) {
        const auto frame = make_frame(seq);
        std::span<const std::byte> remaining{frame};
        while (!remaining.empty()) {
            if (monotonic_ns() >= deadline) return ETIMEDOUT;
            const auto n = ::write(master, remaining.data(), remaining.size());
            if (n > 0) { // 续发
                remaining = remaining.subspan(static_cast<std::size_t>(n)); // 视图截断剩余部分
                continue;
            }
            if (n == 0) return EIO;
            if (errno == EINTR) continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK) return errno;
            if (const int error = wait_writable(master, deadline)) return error;
        }

        // 第 0 包为空，后续取以序号结尾的变长后缀。UDP 重试必须保留整包边界。
        const auto packet = std::span{frame}.last(seq);
        for (;;) {
            if (monotonic_ns() >= deadline) return ETIMEDOUT;
            const auto result = udp.send_to(packet, target);
            if (result.status == IoStatus::Ok) {
                if (result.bytes_transferred != packet.size()) return EIO;
                break;
            }
            if (result.status == IoStatus::Interrupted) continue;
            if (result.status != IoStatus::WouldBlock) {
                return result.sys_errno != 0 ? result.sys_errno : EIO;
            }
            if (const int error = wait_writable(udp.native_handle(), deadline)) return error;
        }
    }
    return 0;
}

void receive_and_check(SerialTransport& serial, UdpTransport& udp, UdpEndpoint source,
                       std::int64_t deadline) {
    pollfd fds[]{{serial.native_handle(), POLLIN, 0}, {udp.native_handle(), POLLIN, 0}};
    std::size_t offset = 0;
    std::size_t seq = 0;
    constexpr auto total_bytes = frame_count * frame_size;
    while (offset < total_bytes || seq < frame_count) {
        ASSERT_EQ(poll_until(fds, deadline), 0)
            << "已收串口字节数=" << offset << "，UDP 包数=" << seq;

        if (fds[0].revents & POLLIN) {
            // 故意让读缓冲区小于一帧，按流偏移核对，不能假设一次读取对应一次写入。
            std::array<std::byte, 5> buffer{};
            const auto result = serial.read(buffer);
            if (result.status != IoStatus::WouldBlock && result.status != IoStatus::Interrupted) {
                ASSERT_EQ(result.status, IoStatus::Ok) << result.sys_errno;
                ASSERT_GT(result.bytes_transferred, 0U);
                ASSERT_LE(result.bytes_transferred, buffer.size());
                ASSERT_LE(result.bytes_transferred, total_bytes - offset);
                for (std::size_t i = 0; i < result.bytes_transferred; ++i, ++offset) {
                    const auto frame = make_frame(offset / frame_size);
                    ASSERT_EQ(buffer[i], frame[offset % frame_size]) << "串口偏移=" << offset;
                }
            }
        }

        if (fds[1].revents & POLLIN) {
            Frame buffer{};
            const auto result = udp.recv(buffer);
            if (result.status == IoStatus::WouldBlock || result.status == IoStatus::Interrupted) {
                continue;
            }
            SCOPED_TRACE(seq);
            ASSERT_LT(seq, frame_count);
            ASSERT_EQ(result.status, IoStatus::Ok) << result.sys_errno;
            ASSERT_EQ(result.peer, source);
            ASSERT_EQ(result.datagram_size, seq);
            ASSERT_EQ(result.bytes_copied, seq);
            const auto frame = make_frame(seq);
            const auto expected = std::span{frame}.last(seq);
            for (std::size_t i = 0; i < expected.size(); ++i) {
                ASSERT_EQ(buffer[i], expected[i]) << "UDP 包内偏移=" << i;
            }
            ++seq;
        }
    }
}

void run_exchange() {
    UniqueFd master{::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC)};
    ASSERT_TRUE(master.valid()) << errno;
    ASSERT_EQ(::grantpt(master.get()), 0) << errno;
    ASSERT_EQ(::unlockpt(master.get()), 0) << errno;
    char path[128]{};
    ASSERT_EQ(::ptsname_r(master.get(), path, sizeof(path)), 0) << errno;

    SerialTransport serial;
    // open 成功意味着从端已完成 raw 8N1 配置和按掩码回读校验。
    ASSERT_EQ(serial.open({path}).status, IoStatus::Ok);
    UdpTransport udp;
    UdpTransport tx;
    ASSERT_EQ(udp.open(loopback).status, IoStatus::Ok);
    ASSERT_EQ(tx.open(loopback).status, IoStatus::Ok);
    const auto target = udp.local_endpoint();
    const auto source = tx.local_endpoint();
    ASSERT_GT(target.port, 0);
    ASSERT_GT(source.port, 0);
    ASSERT_EQ(target.ipv4, loopback.ipv4);
    ASSERT_EQ(source.ipv4, loopback.ipv4);

    std::latch ready{1};
    std::latch done{1};
    int send_error = 0;
    const auto deadline = monotonic_ns() + 3'000'000'000LL;
    std::jthread sender([&, master = std::move(master), tx = std::move(tx)]() mutable {
        ready.wait();
        send_error = send_inputs(master.get(), tx, target, deadline);
        // 即使发送失败也等接收端退出，防止提前挂断冲掉仍在排队的尾帧。
        done.wait();
        master.reset();
    });
    {
        // 断言提前返回或异常展开时，也必须先解除发端等待，再由 jthread 回收线程。
        struct AckOnExit {
            std::latch& done;
            ~AckOnExit() { done.count_down(); }
        } ack{done};
        ready.count_down();
        receive_and_check(serial, udp, source, deadline);
    }
    sender.join();
    EXPECT_EQ(send_error, 0);
}

auto open_fd_count() {
    using Iterator = std::filesystem::directory_iterator;
    return std::distance(Iterator{"/proc/self/fd"}, Iterator{});
}

TEST(TransportIntegrationTest, ReceivesRawStreamAndDatagramsAndReleasesAllHandles) {
    // 两次计数均在单线程阶段，目录遍历自身的 fd 对差值没有影响。
    const auto before = open_fd_count();
    run_exchange();
    EXPECT_EQ(open_fd_count(), before);
}

}  // namespace
}  // namespace roboedge
