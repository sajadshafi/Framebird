#include "framebird/util/log.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace framebird {
namespace {

std::string_view level_name(LogLevel level) {
    switch (level) {
    case LogLevel::Debug: return "debug";
    case LogLevel::Info: return "info";
    case LogLevel::Warning: return "warn";
    case LogLevel::Error: return "error";
    }
    return "?";
}

void default_sink(LogLevel level, std::string_view message) {
    const std::string line = std::format("[framebird:{}] {}\n", level_name(level), message);
    std::fputs(line.c_str(), stderr);
#if defined(_WIN32)
    OutputDebugStringA(line.c_str());
#endif
}

struct LogState {
    std::mutex mutex;
    LogSink sink = default_sink;
    std::atomic<LogLevel> min_level{LogLevel::Info};
};

LogState& state() {
    static LogState instance;
    return instance;
}

} // namespace

void set_log_sink(LogSink sink) {
    std::scoped_lock lock(state().mutex);
    state().sink = sink ? std::move(sink) : LogSink(default_sink);
}

void set_min_log_level(LogLevel level) {
    state().min_level = level;
}

bool log_enabled(LogLevel level) {
    return level >= state().min_level.load();
}

void log_message(LogLevel level, std::string_view message) {
    std::scoped_lock lock(state().mutex);
    state().sink(level, message);
}

} // namespace framebird
