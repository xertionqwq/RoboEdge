#include "roboedge/transport/serial_transport.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <iterator>
#include <optional>
#include <poll.h>
#include <termios.h>
#include <type_traits>
#include <unistd.h>
#include <utility>

namespace roboedge {
namespace {

static_assert(!std::is_copy_constructible_v<SerialTransport>);
static_assert(!std::is_copy_assignable_v<SerialTransport>);
static_assert(std::is_nothrow_move_constructible_v<SerialTransport>);
static_assert(std::is_nothrow_move_assignable_v<SerialTransport>);

// 链接器会包装整个测试程序的调用。只拦截目标从端，避免干扰主端和 GTest 输出。
struct SyscallProbe {
    int fd{-1};
    int reads{};
    int writes{};
    std::optional<int> error;  // 0 模拟无进展，正值模拟对应 errno，未设置则透传。
    int attr_calls{};
    int (*on_readback)(termios&){};
};
thread_local SyscallProbe probe;

extern "C" ssize_t __real_read(int, void*, std::size_t);
extern "C" ssize_t __real_write(int, const void*, std::size_t);
extern "C" int __real_tcgetattr(int, termios*);

ssize_t injected_result() {
    // 只注入一次，使错误的内部重试能被计数断言捕获，避免测试无限循环。
    const int error = *std::exchange(probe.error, std::nullopt);
    errno = error == 0 ? EBUSY : error;  // 返回 0 时不应把残留 errno 传给调用者。
    return error == 0 ? 0 : -1;
}

extern "C" ssize_t __wrap_read(int fd, void* data, std::size_t size) {
    if (fd >= 0 && fd == probe.fd) {
        ++probe.reads;
        if (probe.error) return injected_result();
    }
    return __real_read(fd, data, size);
}

extern "C" ssize_t __wrap_write(int fd, const void* data, std::size_t size) {
    if (fd >= 0 && fd == probe.fd) {
        ++probe.writes;
        if (probe.error) return injected_result();
    }
    return __real_write(fd, data, size);
}

extern "C" int __wrap_tcgetattr(int fd, termios* attrs) {
    const int result = __real_tcgetattr(fd, attrs);
    // 保留首次配置读取，仅改动 tcsetattr 之后的回读结果。
    if (result == 0 && probe.on_readback && ++probe.attr_calls == 2) {
        return probe.on_readback(*attrs);
    }
    return result;
}

auto open_fd_count() {
    // 两次遍历都包含目录自身的 fd，在单线程测试中只比较差值。
    using Iterator = std::filesystem::directory_iterator;
    return std::distance(Iterator{"/proc/self/fd"}, Iterator{});
}

void expect_result(IoResult result, IoStatus status, int error = 0, std::size_t bytes = 0) {
    EXPECT_EQ(result.status, status);
    EXPECT_EQ(result.sys_errno, error);
    EXPECT_EQ(result.bytes_transferred, bytes);
}

void expect_inactive(SerialTransport& serial) {
    EXPECT_FALSE(serial.is_open());
    EXPECT_EQ(serial.native_handle(), -1);
    std::array<std::byte, 1> data{};
    expect_result(serial.read(data), IoStatus::InvalidArgument);
    expect_result(serial.write(data), IoStatus::InvalidArgument);
    // 无效对象的状态检查优先于零长操作。
    expect_result(serial.read({}), IoStatus::InvalidArgument);
    expect_result(serial.write({}), IoStatus::InvalidArgument);
}

class SerialTransportTest : public ::testing::Test {
protected:
    void SetUp() override {
        master.reset(::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC));
        ASSERT_TRUE(master.valid());
        ASSERT_EQ(::grantpt(master.get()), 0);
        ASSERT_EQ(::unlockpt(master.get()), 0);
        char path[128]{};
        ASSERT_EQ(::ptsname_r(master.get(), path, sizeof(path)), 0);
        config.path = path;
    }

    void TearDown() override { probe = {}; }

    void expect_open_failure(const SerialConfig& candidate, IoStatus status, int error) {
        SCOPED_TRACE(candidate.path);
        const auto before = open_fd_count();
        expect_result(serial.open(candidate), status, error);
        EXPECT_EQ(open_fd_count(), before);
        EXPECT_FALSE(serial.is_open());
        EXPECT_EQ(serial.native_handle(), -1);
    }

    UniqueFd master;
    SerialConfig config;
    SerialTransport serial;
};

TEST_F(SerialTransportTest, OpensNonblockingRaw8N1AtEverySupportedSpeed) {
    // PTY 默认通常未启用 IXOFF/IXANY，先置位才能发现漏清软件流控的回归。
    UniqueFd slave{::open(config.path.c_str(), O_RDWR | O_NOCTTY | O_CLOEXEC)};
    ASSERT_TRUE(slave.valid());
    termios attrs{};
    ASSERT_EQ(::tcgetattr(slave.get(), &attrs), 0);
    attrs.c_iflag |= IXOFF | IXANY;
    attrs.c_cc[VMIN] = 0;
    attrs.c_cc[VTIME] = 3;
    ASSERT_EQ(::tcsetattr(slave.get(), TCSANOW, &attrs), 0);

    constexpr std::pair<std::uint32_t, speed_t> speeds[] = {
        {9600, B9600}, {19200, B19200}, {38400, B38400}, {57600, B57600},
        {115200, B115200}, {230400, B230400}, {460800, B460800}, {921600, B921600},
    };
    for (const auto& [rate, speed] : speeds) {
        SCOPED_TRACE(rate);
        expect_result(serial.open({config.path, rate}), IoStatus::Ok);
        ASSERT_TRUE(serial.is_open());
        const int fd = serial.native_handle();
        const int flags = ::fcntl(fd, F_GETFL);
        const int fd_flags = ::fcntl(fd, F_GETFD);
        ASSERT_GE(flags, 0);
        ASSERT_GE(fd_flags, 0);
        EXPECT_EQ(flags & O_ACCMODE, O_RDWR);
        EXPECT_NE(flags & O_NONBLOCK, 0);
        EXPECT_NE(fd_flags & FD_CLOEXEC, 0);

        ASSERT_EQ(::tcgetattr(fd, &attrs), 0);
        EXPECT_EQ(::cfgetispeed(&attrs), speed);
        EXPECT_EQ(::cfgetospeed(&attrs), speed);
        EXPECT_EQ(attrs.c_iflag & (IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR |
                                   ICRNL | IXON | IXOFF | IXANY), 0U);
        EXPECT_EQ(attrs.c_oflag & OPOST, 0U);
        EXPECT_EQ(attrs.c_lflag & (ECHO | ECHONL | ICANON | ISIG | IEXTEN), 0U);
        EXPECT_EQ(attrs.c_cflag & CSIZE, CS8);
        EXPECT_EQ(attrs.c_cflag & (CREAD | CLOCAL), CREAD | CLOCAL);
        EXPECT_EQ(attrs.c_cflag & (PARENB | CSTOPB | CRTSCTS), 0U);
        EXPECT_EQ(attrs.c_cc[VMIN], 1);
        EXPECT_EQ(attrs.c_cc[VTIME], 0);
        serial.close();
    }
}

TEST_F(SerialTransportTest, IgnoresUnrelatedReadbackBits) {
    probe.on_readback = [](termios& attrs) {
        attrs.c_oflag ^= ONLCR;  // OPOST 已禁用，ONLCR 不影响原始字节流。
        return 0;
    };
    expect_result(serial.open(config), IoStatus::Ok);
    EXPECT_EQ(probe.attr_calls, 2);
    EXPECT_TRUE(serial.is_open());
}

TEST_F(SerialTransportTest, RejectsMismatchedReadbackAndReleasesCandidate) {
    probe.on_readback = [](termios& attrs) {
        attrs.c_iflag |= IXOFF;
        return 0;
    };
    expect_open_failure(config, IoStatus::InvalidArgument, 0);
    EXPECT_EQ(probe.attr_calls, 2);
}

TEST_F(SerialTransportTest, PreservesReadbackFailureAndReleasesCandidate) {
    probe.on_readback = [](termios&) {
        errno = EIO;
        return -1;
    };
    expect_open_failure(config, IoStatus::Error, EIO);
    EXPECT_EQ(probe.attr_calls, 2);
}

TEST_F(SerialTransportTest, RejectsInvalidConfigMissingPathAndRegularFileWithoutLeaks) {
    expect_open_failure({}, IoStatus::InvalidArgument, 0);
    expect_open_failure({config.path + '\0' + "suffix"}, IoStatus::InvalidArgument, 0);
    expect_open_failure({config.path, 12345}, IoStatus::InvalidArgument, 0);

    char path[] = "/tmp/roboedge-serial-XXXXXX";
    UniqueFd file{::mkstemp(path)};
    ASSERT_TRUE(file.valid());
    ASSERT_EQ(::unlink(path), 0);
    // 删除目录项后，原路径保证不存在，仍可经持有的 fd 打开同一普通文件。
    expect_open_failure({path}, IoStatus::Error, ENOENT);
    expect_open_failure({"/proc/self/fd/" + std::to_string(file.get())}, IoStatus::Error, ENOTTY);
}

TEST_F(SerialTransportTest, RejectsReopenWithoutChangingLiveConnection) {
    ASSERT_EQ(serial.open(config).status, IoStatus::Ok);
    const int fd = serial.native_handle();
    const auto before = open_fd_count();
    expect_result(serial.open({config.path, 9600}), IoStatus::InvalidArgument);
    EXPECT_EQ(open_fd_count(), before);
    ASSERT_EQ(serial.native_handle(), fd);
    termios attrs{};
    ASSERT_EQ(::tcgetattr(fd, &attrs), 0);
    EXPECT_EQ(::cfgetospeed(&attrs), B115200);
    const std::array data{std::byte{0x5a}};
    expect_result(serial.write(data), IoStatus::Ok, 0, 1);
    pollfd ready{master.get(), POLLIN, 0};
    ASSERT_EQ(::poll(&ready, 1, 1000), 1);
    std::byte received{};
    ASSERT_EQ(::read(master.get(), &received, 1), 1);
    EXPECT_EQ(received, data.front());
}

TEST_F(SerialTransportTest, MovesTransferOwnershipAndRepeatedCloseIsSafe) {
    expect_inactive(serial);
    ASSERT_EQ(serial.open(config).status, IoStatus::Ok);
    const int fd = serial.native_handle();
    SerialTransport moved{std::move(serial)};
    expect_inactive(serial);
    serial.close();
    EXPECT_EQ(moved.native_handle(), fd);
    SerialTransport target;
    target = std::move(moved);
    expect_inactive(moved);
    moved.close();
    ASSERT_EQ(target.native_handle(), fd);
    ASSERT_NE(::fcntl(fd, F_GETFD), -1);
    target.close();
    ASSERT_EQ(::fcntl(fd, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);
    // 复用刚释放的编号，检测重复关闭是否会误伤新所有者。
    UniqueFd reused{::fcntl(master.get(), F_DUPFD_CLOEXEC, fd)};
    ASSERT_EQ(reused.get(), fd);
    target.close();
    expect_inactive(target);
    EXPECT_NE(::fcntl(reused.get(), F_GETFD), -1);
}

TEST_F(SerialTransportTest, EmptyBuffersSkipBothSyscalls) {
    ASSERT_EQ(serial.open(config).status, IoStatus::Ok);
    probe.fd = serial.native_handle();
    expect_result(serial.read({}), IoStatus::Ok);
    expect_result(serial.write({}), IoStatus::Ok);
    EXPECT_EQ(probe.reads, 0);
    EXPECT_EQ(probe.writes, 0);
}

TEST_F(SerialTransportTest, IdlePeerWouldBlockAndHangupDisconnects) {
    ASSERT_EQ(serial.open(config).status, IoStatus::Ok);
    std::array<std::byte, 1> data{};
    expect_result(serial.read(data), IoStatus::WouldBlock, EAGAIN);
    master.reset();
    // 挂断可表现为 EOF 或驱动错误，真实 PTY 只约束归一化结果。
    for (const auto result : {serial.read(data), serial.write(data)}) {
        EXPECT_EQ(result.status, IoStatus::Disconnected);
        EXPECT_EQ(result.bytes_transferred, 0U);
    }
}

TEST_F(SerialTransportTest, MapsZeroProgressAndPreservesReadAndWriteErrors) {
    ASSERT_EQ(serial.open(config).status, IoStatus::Ok);
    probe.fd = serial.native_handle();
    std::array<std::byte, 1> data{};
    for (int error : {0, EIO, ENODEV, ENXIO, EPIPE, EINTR, EAGAIN, EINVAL}) {
        SCOPED_TRACE(error);
        const auto status = error == EINTR ? IoStatus::Interrupted :
                            error == EAGAIN ? IoStatus::WouldBlock :
                            error == EINVAL ? IoStatus::Error : IoStatus::Disconnected;
        probe.reads = probe.writes = 0;
        probe.error = error;
        expect_result(serial.read(data), status, error);
        probe.error = error;
        expect_result(serial.write(data), error == 0 ? IoStatus::Error : status, error);
        EXPECT_EQ(probe.reads, 1);
        EXPECT_EQ(probe.writes, 1);
    }
}

}  // namespace
}  // namespace roboedge
