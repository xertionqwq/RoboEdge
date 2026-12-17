#pragma once

#include <cstdint>
#include <string_view>

namespace roboedge {
    
/*
* 零堆分配极简日志回调槽
* 纯函数指针 + void* 上下文
* 限制：在线程启动前注册、运行期严禁替换，等所有线程结束后才能销毁
*      回调必须线程安全且非阻塞
*/

enum class LogLevel : std::uint8_t { Debug, Info, Warn, Error };

using LogCallback = void (*)(LogLevel, std::string_view tag, std::string_view msg,
                             void* user_data) noexcept;

struct LogSink {
    LogCallback callback{};
    void* user_data{};
};

// 工作线程启动前注册，运行期间禁止替换。所有日志调用线程退出并 join 后，
// 才可用 set_log_sink({}) 注销并销毁 user_data，避免回调和上下文发生数据竞争。
void set_log_sink(LogSink sink) noexcept;

// 回调在调用线程同步执行，必须线程安全、非阻塞且不抛异常。两个视图仅在回调期间有效。
void log(LogLevel level, std::string_view tag, std::string_view msg) noexcept;

}  // namespace roboedge
