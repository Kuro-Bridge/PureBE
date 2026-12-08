#pragma once

#include <string_view>

namespace kurobridge::purebe::core::server {

enum class LogLevel {
    Debug,
    Info,
    Warn,
    Error,
};

// 核心层统一日志抽象，由各平台薄壳（Endstone / LeviLamina）实现并注入。
class KbLogger {
  public:
    virtual ~KbLogger() = default;
    virtual void log(LogLevel level, std::string_view message) = 0;

    void debug(std::string_view message) {
        log(LogLevel::Debug, message);
    }
    void info(std::string_view message) {
        log(LogLevel::Info, message);
    }
    void warn(std::string_view message) {
        log(LogLevel::Warn, message);
    }
    void error(std::string_view message) {
        log(LogLevel::Error, message);
    }
};

} // namespace kurobridge::purebe::core::server
