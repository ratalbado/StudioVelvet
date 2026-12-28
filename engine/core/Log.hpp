#pragma once

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace velvet {

enum class LogLevel {
    Info,
    Warning,
    Error
};

struct LogEntry {
    LogLevel level = LogLevel::Info;
    std::string message;
};

class Logger {
public:
    static void Log(LogLevel level, std::string_view message);
    static void Info(std::string_view message);
    static void Warn(std::string_view message);
    static void Error(std::string_view message);

    static std::vector<LogEntry> Snapshot();
    static void Clear();

private:
    static constexpr size_t kMaxEntries = 2000;
    static std::mutex s_mutex;
    static std::vector<LogEntry> s_entries;
};

} // namespace velvet