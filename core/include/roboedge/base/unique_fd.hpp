#pragma once

#include <unistd.h>
#include <utility>

namespace roboedge {

// Linux 文件描述符的独占 RAII 句柄：禁止拷贝、支持移动，移动后源对象 valid()==false。
class UniqueFd {
public:
    UniqueFd() noexcept = default;
    explicit UniqueFd(int fd) noexcept : fd_(fd) {}
    ~UniqueFd() noexcept { reset(); }

    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    UniqueFd(UniqueFd&& other) noexcept : fd_(other.release()) {}
    UniqueFd& operator=(UniqueFd&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    // C++17 引入, 告知调用方不可忽视返回值, 否则编译器报警告
    [[nodiscard]] int get() const noexcept { return fd_; }
    [[nodiscard]] bool valid() const noexcept { return fd_ >= 0; }
    [[nodiscard]] int release() noexcept { return std::exchange(fd_, -1); }

    void reset(int new_fd = -1) noexcept {
        if (new_fd == fd_) {
            return;
        }
        if (valid()) {
            // Linux 在 close 返回 EINTR 时也可能已复用该编号，重试会误关别人的 fd。
            ::close(fd_);
        }
        fd_ = new_fd;
    }

private:
    int fd_{-1};
};

}  // namespace roboedge
