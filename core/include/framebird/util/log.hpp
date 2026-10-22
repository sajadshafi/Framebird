#pragma once

#include <format>
#include <functional>
#include <string_view>

namespace framebird {

enum class LogLevel { Debug, Info, Warning, Error };

using LogSink = std::function<void(LogLevel, std::string_view)>;

// Replaces the process-wide log sink. The default sink writes to stderr
// (and the debugger output window on Windows).
void set_log_sink(LogSink sink);
void set_min_log_level(LogLevel level);

void log_message(LogLevel level, std::string_view message);
[[nodiscard]] bool log_enabled(LogLevel level);

template <typename... Args>
void log_debug(std::format_string<Args...> fmt, Args&&... args) {
    if (log_enabled(LogLevel::Debug)) {
        log_message(LogLevel::Debug, std::format(fmt, std::forward<Args>(args)...));
    }
}

template <typename... Args>
void log_info(std::format_string<Args...> fmt, Args&&... args) {
    if (log_enabled(LogLevel::Info)) {
        log_message(LogLevel::Info, std::format(fmt, std::forward<Args>(args)...));
    }
}

template <typename... Args>
void log_warning(std::format_string<Args...> fmt, Args&&... args) {
    if (log_enabled(LogLevel::Warning)) {
        log_message(LogLevel::Warning, std::format(fmt, std::forward<Args>(args)...));
    }
}

template <typename... Args>
void log_error(std::format_string<Args...> fmt, Args&&... args) {
    if (log_enabled(LogLevel::Error)) {
        log_message(LogLevel::Error, std::format(fmt, std::forward<Args>(args)...));
    }
}

} // namespace framebird
