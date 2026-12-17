#include "roboedge/base/io_result.hpp"
#include "roboedge/base/log_sink.hpp"
#include "roboedge/base/time.hpp"
#include "roboedge/base/unique_fd.hpp"

#include <gtest/gtest.h>

#include <cerrno>
#include <fcntl.h>
#include <type_traits>
#include <utility>

namespace roboedge {
namespace {

static_assert(!std::is_copy_constructible_v<UniqueFd>);
static_assert(!std::is_copy_assignable_v<UniqueFd>);
static_assert(std::is_nothrow_move_constructible_v<UniqueFd>);
static_assert(std::is_nothrow_move_assignable_v<UniqueFd>);

// 模拟 Linux 已释放编号但 close 报 EINTR，若代码重试，记录次数并避免误关其他句柄。
int interrupted_fd = -1;
int interrupted_calls = 0;
int invalid_calls = 0;

extern "C" int __real_close(int fd);
extern "C" int __wrap_close(int fd) {
    if (fd < 0) {
        ++invalid_calls;
    } else if (fd == interrupted_fd) {
        if (++interrupted_calls == 1) {
            __real_close(fd);
            errno = EINTR;
            return -1;
        }
        return 0;
    }
    return __real_close(fd);
}

int open_null() {
    return ::open("/dev/null", O_RDONLY | O_CLOEXEC);
}

void expect_closed(int fd) {
    const int result = ::fcntl(fd, F_GETFD);
    const int error = errno;
    EXPECT_EQ(result, -1);
    EXPECT_EQ(error, EBADF);
}

TEST(UniqueFdTest, MovesTransferOwnershipAndCloseReplacedDescriptor) {
    int original;
    {
        UniqueFd target{open_null()};
        ASSERT_TRUE(target.valid());
        const int replaced = target.get();
        {
            UniqueFd source{open_null()};
            ASSERT_TRUE(source.valid());
            original = source.get();
            UniqueFd intermediate{std::move(source)};
            EXPECT_EQ(source.get(), -1);
            EXPECT_EQ(intermediate.get(), original);
            target = std::move(intermediate);
            EXPECT_EQ(intermediate.get(), -1);
            expect_closed(replaced);
        }
        EXPECT_EQ(target.get(), original);
        EXPECT_NE(::fcntl(original, F_GETFD), -1);
    }
    expect_closed(original);
}

TEST(UniqueFdTest, ResetReplacesOnlyDistinctDescriptorsAndReleaseDetaches) {
    UniqueFd owner;
    {
        UniqueFd fd{open_null()};
        ASSERT_TRUE(fd.valid());
        const int first = fd.get();
        fd.reset(first);
        EXPECT_EQ(fd.get(), first);
        EXPECT_NE(::fcntl(first, F_GETFD), -1);
        const int second = open_null();
        ASSERT_GE(second, 0);
        fd.reset(second);
        expect_closed(first);
        owner.reset(fd.release());
        EXPECT_EQ(owner.get(), second);
        EXPECT_EQ(fd.get(), -1);
    }
    const int released = owner.get();
    EXPECT_NE(::fcntl(released, F_GETFD), -1);
    owner.reset();
    EXPECT_EQ(owner.get(), -1);
    expect_closed(released);
}

TEST(UniqueFdTest, NeverRetriesInterruptedCloseOrClosesInvalidFd) {
    interrupted_calls = invalid_calls = 0;
    {
        UniqueFd fd{open_null()};
        ASSERT_TRUE(fd.valid());
        interrupted_fd = fd.get();
        fd.reset();
        EXPECT_EQ(fd.get(), -1);
        fd.reset();
    }
    interrupted_fd = -1;
    EXPECT_EQ(interrupted_calls, 1);
    EXPECT_EQ(invalid_calls, 0);
}

TEST(IoResultTest, PreservesSystemErrorsAndSeparatesInvalidArguments) {
    for (int error : {EAGAIN, EWOULDBLOCK, EINTR, EINVAL}) {
        const auto result = IoResult::from_errno(error);
        const auto expected = error == EINTR ? IoStatus::Interrupted :
                              error == EINVAL ? IoStatus::Error : IoStatus::WouldBlock;
        EXPECT_EQ(result.status, expected);
        EXPECT_EQ(result.sys_errno, error);
        EXPECT_EQ(result.bytes_transferred, 0U);
    }
    errno = EINVAL;
    EXPECT_EQ(IoResult{IoStatus::InvalidArgument}.sys_errno, 0);
}

TEST(IoResultTest, SeparatesTransferredBytesFromOriginalLength) {
    const IoResult partial{IoStatus::Ok, 3};
    EXPECT_EQ(partial.bytes_transferred, 3U);
    EXPECT_EQ(partial.sys_errno, 0);
    const auto truncated = IoResult::from_datagram(128, 32);
    EXPECT_EQ(truncated.status, IoStatus::Truncated);
    EXPECT_EQ(truncated.bytes_transferred, 32U);
    EXPECT_EQ(truncated.datagram_size, 128U);
    EXPECT_EQ(truncated.sys_errno, 0);
    EXPECT_EQ(IoResult::from_datagram(32, 32).status, IoStatus::Ok);
}

TEST(TimeTest, UsesMonotonicNanoseconds) {
    timespec before{}, after{};
    ASSERT_EQ(::clock_gettime(CLOCK_MONOTONIC, &before), 0);
    const auto first = monotonic_ns();
    const auto second = monotonic_ns();
    ASSERT_EQ(::clock_gettime(CLOCK_MONOTONIC, &after), 0);
    EXPECT_GE(first, before.tv_sec * 1'000'000'000LL + before.tv_nsec);
    EXPECT_GE(second, first);
    EXPECT_LE(second, after.tv_sec * 1'000'000'000LL + after.tv_nsec);
}

TEST(LogSinkTest, DispatchesSynchronouslyOnlyWhileRegistered) {
    struct Capture {
        int count{};
        bool matches{};
    } capture;
    auto callback = [](LogLevel level, std::string_view tag, std::string_view msg,
                       void* data) noexcept {
        auto& current = *static_cast<Capture*>(data);
        ++current.count;
        current.matches = level == LogLevel::Warn && tag == "serial" && msg == "timeout";
    };
    log(LogLevel::Debug, "test", "before");
    set_log_sink({callback, &capture});
    log(LogLevel::Warn, "serial", "timeout");
    EXPECT_EQ(capture.count, 1);
    set_log_sink({});
    log(LogLevel::Error, "test", "after");
    EXPECT_EQ(capture.count, 1);
    EXPECT_TRUE(capture.matches);
}

}  // namespace
}  // namespace roboedge
