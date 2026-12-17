#include "roboedge/base/unique_fd.hpp"
#include "roboedge/transport/serial_transport.hpp"
#include "roboedge/transport/udp_transport.hpp"

#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <span>
#include <string_view>
#include <system_error>
#include <thread>
#include <unistd.h>

namespace {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;
using Frame = std::array<std::byte, 12>;
using roboedge::IoResult;
using roboedge::IoStatus;

struct Options {
    std::string_view mode;
    std::uint32_t count{10};
    int interval_ms{10};
    int timeout_ms{5000};
    bool handshake{true};
    roboedge::UdpEndpoint peer{{127, 0, 0, 1}, 0};
    roboedge::SerialConfig serial;
};

constexpr auto usage = R"(用法：
  roboedge-sim --help
  roboedge-sim --mode pty [--no-handshake]
  roboedge-sim --mode udp --port <1-65535> [--host <IPv4>]  默认 127.0.0.1
  roboedge-sim --mode serial-send --serial-device <路径> [--baud <速率>]
  roboedge-sim --mode serial-recv --serial-device <路径> [--baud <速率>]
通用选项：
  --count <N>         帧数，正整数，默认 10
  --interval-ms <ms>  发送间隔，允许 0，默认 10
  --timeout-ms <ms>   每次握手、单帧写入或整批接收的时限，正整数，默认 5000
帧格式为 52 00 03 0D 0A 11 13 FF + 从 0 开始的 32 位大端序号，UDP 每包一帧。
PTY 输出 PTY_SLAVE=<路径>，从端配置 raw 后向 stdin 写 READY 行，收齐后写 ACK 行。
READY 超时失败，ACK 超时正常退出。--no-handshake 跳过两次等待。
物理串口默认 115200 8N1，先启动接收端，两端使用相同的波特率和帧数。
)";

bool parse_number(std::string_view text, auto& value) {
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

bool parse_options(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view key = argv[i];
        if (key == "--no-handshake") {
            options.handshake = false;
            continue;
        }
        if (++i == argc || std::string_view{argv[i]}.starts_with("--")) {
            std::cerr << "缺少参数值或选项无效 " << key << '\n';
            return false;
        }
        const std::string_view value = argv[i];
        bool valid = true;
        if (key == "--mode") {
            options.mode = value;
        } else if (key == "--serial-device") {
            options.serial.path = value;
        } else if (key == "--host") {
            valid = roboedge::parse_ipv4(value, options.peer.ipv4);
        } else if (key == "--count") {
            valid = parse_number(value, options.count) && options.count > 0;
        } else if (key == "--interval-ms") {
            valid = parse_number(value, options.interval_ms) && options.interval_ms >= 0;
        } else if (key == "--timeout-ms") {
            valid = parse_number(value, options.timeout_ms) && options.timeout_ms > 0;
        } else if (key == "--port") {
            valid = parse_number(value, options.peer.port) && options.peer.port > 0;
        } else if (key == "--baud") {
            valid = parse_number(value, options.serial.baud_rate) && options.serial.baud_rate > 0;
        } else {
            valid = false;
        }
        if (!valid) {
            std::cerr << "无效参数 " << key << ' ' << value << '\n';
            return false;
        }
    }
    if (options.mode == "udp" && options.peer.port == 0) {
        std::cerr << "UDP 模式需要 --port\n";
        return false;
    }
    if (options.mode == "serial-send" || options.mode == "serial-recv") {
        if (options.serial.path.empty()) {
            std::cerr << "串口模式需要 --serial-device\n";
            return false;
        }
    } else if (options.mode != "pty" && options.mode != "udp") {
        std::cerr << "缺少或无效的 --mode\n";
        return false;
    }
    return true;
}

Frame make_frame(std::uint32_t seq) {
    // 控制字符能暴露行规程改写和软件流控错误，显式编码避免依赖宿主字节序。
    using Byte = std::byte;
    return {Byte{0x52}, Byte{0x00}, Byte{0x03}, Byte{0x0D}, Byte{0x0A}, Byte{0x11},
            Byte{0x13}, Byte{0xFF}, Byte(seq >> 24), Byte(seq >> 16), Byte(seq >> 8), Byte(seq)};
}

enum class Wait { Ready, Timeout, Error };

Wait wait_fd(int fd, short events, Clock::time_point deadline) {
    pollfd item{fd, events, 0};
    for (;;) {
        // 重试和分片读取共用原截止时间，避免信号或零星输入无限续期。
        const auto left = std::chrono::ceil<Milliseconds>(deadline - Clock::now()).count();
        if (left <= 0) {
            return Wait::Timeout;
        }
        const int rc = ::poll(&item, 1, static_cast<int>(left));
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        if (rc < 0) {
            std::perror("poll");
            return Wait::Error;
        }
        if (rc == 0) {
            return Wait::Timeout;
        }
        // 管道关闭时 POLLIN 与 POLLHUP 可以同时到达，必须先消费剩余数据。
        if ((item.revents & events) || (events == POLLIN && (item.revents & POLLHUP))) {
            return Wait::Ready;
        }
        std::cerr << "poll 设备异常 revents=" << item.revents << '\n';
        return Wait::Error;
    }
}

bool wait_handshake(std::string_view token, int timeout_ms) {
    const auto deadline = Clock::now() + Milliseconds(timeout_ms);
    std::array<char, 6> line{};  // 最长有效内容为 READY 加可选的 CR。
    std::size_t size = 0;
    for (;;) {
        const auto state = wait_fd(STDIN_FILENO, POLLIN, deadline);
        if (state == Wait::Timeout) {
            std::cerr << "等待 " << token << " 超时\n";
            return token == "ACK";
        }
        if (state == Wait::Error) {
            return false;
        }
        // 不使用带预读的 stdio，避免同一次写入的 ACK 留在用户态而 poll 看不到。
        char ch{};
        const auto n = ::read(STDIN_FILENO, &ch, 1);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        if (n < 0) {
            std::perror("read stdin");
            return false;
        }
        if (n == 0) {
            if (token == "ACK") {
                // stdin 提前关闭不代表从端已读完，仍须保留 master 至超时。
                std::this_thread::sleep_until(deadline);
                std::cerr << "等待 ACK 超时（stdin 已关闭）\n";
                return true;
            }
            std::cerr << "收到 READY 前 stdin 已关闭\n";
            return false;
        }
        if (ch == '\n') {
            if (size <= line.size()) {
                std::string_view input(line.data(), size);
                if (input.ends_with('\r')) {
                    input.remove_suffix(1);
                }
                if (input == token) {
                    return true;
                }
            }
            size = 0;
        } else if (size < line.size()) {
            line[size++] = ch;
        } else {
            size = line.size() + 1;  // 超长行整行忽略，不允许前缀匹配。
        }
    }
}

bool io_ok(IoResult result, std::string_view operation) {
    if (result.status == IoStatus::Ok) {
        return true;
    }
    std::cerr << operation << "失败 ";
    if (result.sys_errno != 0) {
        std::cerr << std::strerror(result.sys_errno);
    } else if (result.status == IoStatus::InvalidArgument) {
        std::cerr << "请检查设备配置与波特率";
    } else {
        std::cerr << "设备断开或传输无进展";
    }
    std::cerr << '\n';
    return false;
}

bool send_frames(const Options& options, int fd, auto write_data) {
    for (std::uint32_t seq = 0; seq < options.count; ++seq) {
        if (seq != 0) {
            std::this_thread::sleep_for(Milliseconds(options.interval_ms));
        }
        const auto frame = make_frame(seq);
        std::span<const std::byte> remaining{frame};
        const auto deadline = Clock::now() + Milliseconds(options.timeout_ms);
        while (!remaining.empty()) {
            const auto result = write_data(remaining);
            if (result.status == IoStatus::WouldBlock || result.status == IoStatus::Interrupted) {
                if (wait_fd(fd, POLLOUT, deadline) != Wait::Ready) {
                    std::cerr << "等待可写超时或失败，序号 " << seq << '\n';
                    return false;
                }
                continue;
            }
            if (!io_ok(result, "发送")) {
                return false;
            }
            // 只有字节流可以补写，UDP 补写会产生第二条数据报。
            if (result.bytes_transferred == 0 ||
                (options.mode == "udp" && result.bytes_transferred != frame.size())) {
                std::cerr << "发送不完整，序号 " << seq << '\n';
                return false;
            }
            remaining = remaining.subspan(result.bytes_transferred);
        }
    }
    if (options.mode != "pty") {
        std::cout << "sent_frames=" << options.count << " sent_bytes=" << options.count * Frame{}.size()
                  << '\n';
    }
    return true;
}

bool run_pty(const Options& options) {
    roboedge::UniqueFd master{::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC)};
    if (!master.valid() || ::grantpt(master.get()) != 0 || ::unlockpt(master.get()) != 0) {
        std::perror("创建 PTY");
        return false;
    }
    char slave_path[128]{};
    if (::ptsname_r(master.get(), slave_path, sizeof(slave_path)) != 0 ||
        std::printf("PTY_SLAVE=%s\n", slave_path) < 0 || std::fflush(stdout) != 0) {
        std::perror("获取或输出 PTY 从端路径");
        return false;
    }
    if (options.handshake && !wait_handshake("READY", options.timeout_ms)) {
        return false;
    }
    const bool sent = send_frames(options, master.get(), [&](auto data) {
        const auto n = ::write(master.get(), data.data(), data.size());
        return n < 0 ? IoResult::from_errno(errno)
                     : IoResult{IoStatus::Ok, static_cast<std::size_t>(n)};
    });
    return sent && (!options.handshake || wait_handshake("ACK", options.timeout_ms));
}

bool receive_serial(const Options& options, roboedge::SerialTransport& serial) {
    const auto deadline = Clock::now() + Milliseconds(options.timeout_ms);
    Frame buffer{};
    const auto total = options.count * buffer.size();
    std::size_t received = 0;
    std::size_t mismatches = 0;
    while (received < total) {
        const auto state = wait_fd(serial.native_handle(), POLLIN, deadline);
        if (state != Wait::Ready) {
            if (state == Wait::Timeout) {
                std::cerr << "串口接收超时\n";
            }
            break;
        }
        // 每次最多读取当前帧余量，USB 分片与多帧合并都不改变对账位置。
        const auto offset = received % buffer.size();
        const auto result = serial.read(std::span{buffer}.subspan(offset));
        if (result.status == IoStatus::WouldBlock || result.status == IoStatus::Interrupted) {
            continue;
        }
        if (!io_ok(result, "串口接收")) {
            break;
        }
        const auto expected = make_frame(received / buffer.size());
        for (std::size_t i = 0; i < result.bytes_transferred; ++i) {
            if (buffer[offset + i] != expected[offset + i]) {
                if (mismatches == 0) {
                    std::cerr << "首个错字节偏移 " << received + i << '\n';
                }
                ++mismatches;
            }
        }
        received += result.bytes_transferred;
    }
    std::cout << "received_frames=" << received / buffer.size() << " expected_frames=" << options.count
              << " received_bytes=" << received << " expected_bytes=" << total
              << " mismatched_bytes=" << mismatches << '\n';
    return received == total && mismatches == 0;
}

bool run(const Options& options) {
    if (options.mode == "pty") {
        return run_pty(options);
    }
    if (options.mode == "udp") {
        roboedge::UdpTransport udp;
        return io_ok(udp.open("0.0.0.0", 0), "打开 UDP") &&
               send_frames(options, udp.native_handle(),
                           [&](auto data) { return udp.send_to(data, options.peer); });
    }
    roboedge::SerialTransport serial;
    if (!io_ok(serial.open(options.serial), "打开串口")) {
        return false;
    }
    if (options.mode == "serial-recv") {
        return receive_serial(options, serial);
    }
    return send_frames(options, serial.native_handle(), [&](auto data) { return serial.write(data); });
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view{argv[1]} == "--help") {
        std::cout << usage;
        return 0;
    }
    Options options;
    if (!parse_options(argc, argv, options)) {
        std::cerr << usage;
        return 2;
    }
    return run(options) ? 0 : 1;
}
