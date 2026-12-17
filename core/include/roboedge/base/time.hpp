#pragma once

#include <cstdint>
#include <time.h>

namespace roboedge {

// 返回基于 Linux CLOCK_MONOTONIC 的纳秒单调时间戳，与后续 timerfd 时钟域同源。
[[nodiscard]] inline std::int64_t monotonic_ns() noexcept {
    timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<std::int64_t>(ts.tv_sec) * 1'000'000'000LL +
           static_cast<std::int64_t>(ts.tv_nsec);
}

}  // namespace roboedge
