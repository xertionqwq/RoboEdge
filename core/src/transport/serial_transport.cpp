#include "roboedge/transport/serial_transport.hpp"
#include "roboedge/base/log_sink.hpp"

#include <cerrno>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <utility>

namespace roboedge {
namespace {

constexpr speed_t baud_speed(std::uint32_t baud_rate) noexcept {
    switch (baud_rate) {
        case 9600: return B9600;
        case 19200: return B19200;
        case 38400: return B38400;
        case 57600: return B57600;
        case 115200: return B115200;
        case 230400: return B230400;
        case 460800: return B460800;
        case 921600: return B921600;
        default: return B0;
    }
}

bool matches_raw_8n1(const termios& actual, speed_t speed) noexcept {
    // PTY 驱动会规范化部分标志，只核对影响原始字节流和非阻塞行为的位。
    constexpr tcflag_t input_mask = IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR |
                                   ICRNL | IXON | IXOFF | IXANY;
    constexpr tcflag_t local_mask = ECHO | ECHONL | ICANON | ISIG | IEXTEN;
    constexpr tcflag_t control_mask = CSIZE | CREAD | CLOCAL | PARENB | CSTOPB | CRTSCTS;
    return ::cfgetispeed(&actual) == speed && ::cfgetospeed(&actual) == speed &&
           (actual.c_iflag & input_mask) == 0 && (actual.c_oflag & OPOST) == 0 &&
           (actual.c_lflag & local_mask) == 0 &&
           (actual.c_cflag & control_mask) == (CS8 | CREAD | CLOCAL) &&
           actual.c_cc[VMIN] == 1 && actual.c_cc[VTIME] == 0;
}

IoResult transfer_result(ssize_t count, IoStatus zero_status) noexcept {
    if (count > 0) {
        return {IoStatus::Ok, static_cast<std::size_t>(count)};
    }
    if (count == 0) {
        return {zero_status};
    }
    const int error = errno;
    if (error == EIO || error == ENODEV || error == ENXIO || error == EPIPE) {
        return {IoStatus::Disconnected, 0, error};
    }
    return IoResult::from_errno(error);
}

}  // namespace

IoResult SerialTransport::open(const SerialConfig& config) noexcept {
    const speed_t speed = baud_speed(config.baud_rate);
    // 先检验是否合法
    if (is_open() || speed == B0 || config.path.empty() ||
        config.path.find('\0') != std::string::npos) {
        return {IoStatus::InvalidArgument};
    }

    // 全部配置通过回读校验后才转移所有权，任何中途失败都不留下半打开状态。
    UniqueFd candidate{::open(config.path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC)};
    termios desired{};
    if (!candidate.valid() || ::tcgetattr(candidate.get(), &desired) != 0) {
        return IoResult::from_errno(errno);
    }

    ::cfmakeraw(&desired);
    desired.c_iflag &= ~(IXOFF | IXANY);
    desired.c_oflag &= ~OPOST;
    desired.c_cflag &= ~(CSIZE | PARENB | CSTOPB | CRTSCTS);
    desired.c_cflag |= CS8 | CREAD | CLOCAL;
    // VMIN=0 会让 Linux n_tty 在没有数据时也返回 0，无法与挂断区分。
    desired.c_cc[VMIN] = 1;
    desired.c_cc[VTIME] = 0;

    termios actual{};
    if (::cfsetispeed(&desired, speed) != 0 || ::cfsetospeed(&desired, speed) != 0 ||
        ::tcsetattr(candidate.get(), TCSANOW, &desired) != 0 ||
        ::tcgetattr(candidate.get(), &actual) != 0) {
        return IoResult::from_errno(errno);
    }
    if (!matches_raw_8n1(actual, speed)) {
        roboedge::log(LogLevel::Warn, "serial", "termios readback mismatch after tcsetattr");
        return {IoStatus::InvalidArgument};
    }
    fd_ = std::move(candidate); // 全部通过，转移所有权
    return {};
}

IoResult SerialTransport::read(std::span<std::byte> buffer) noexcept {
    if (!is_open()) {
        return {IoStatus::InvalidArgument};
    }
    if (buffer.empty()) {
        return {};
    }
    return transfer_result(::read(fd_.get(), buffer.data(), buffer.size()), IoStatus::Disconnected);
}

IoResult SerialTransport::write(std::span<const std::byte> data) noexcept {
    if (!is_open()) {
        return {IoStatus::InvalidArgument};
    }
    if (data.empty()) {
        return {};
    }
    // 非空写入没有进展时不能返回成功，否则调用方可能原地空转。
    return transfer_result(::write(fd_.get(), data.data(), data.size()), IoStatus::Error);
}

}  // namespace roboedge
