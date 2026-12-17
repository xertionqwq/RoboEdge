#include "roboedge/base/log_sink.hpp"

namespace roboedge {
namespace {
LogSink sink;
}

void set_log_sink(LogSink new_sink) noexcept {
    sink = new_sink;
}

void log(LogLevel level, std::string_view tag, std::string_view msg) noexcept {
    if (sink.callback) {
        sink.callback(level, tag, msg, sink.user_data);
    }
}

}  // namespace roboedge
