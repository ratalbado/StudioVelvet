#include "engine/core/Log.hpp"

#include <iostream>

namespace lego {

std::mutex Logger::s_mutex;
std::vector<LogEntry> Logger::s_entries;

void Logger::Log(LogLevel level, std::string_view message) {
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_entries.size() >= kMaxEntries) {
            s_entries.erase(s_entries.begin(), s_entries.begin() + 256);
        }
        s_entries.push_back(LogEntry{level, std::string(message)});
    }

    switch (level) {
        case LogLevel::Info:
            std::cout << "[INFO] " << message << '\n';
            break;
        case LogLevel::Warning:
            std::cout << "[WARN] " << message << '\n';
            break;
        case LogLevel::Error:
            std::cerr << "[ERROR] " << message << '\n';
            break;
    }
}

void Logger::Info(std::string_view message) { Log(LogLevel::Info, message); }
void Logger::Warn(std::string_view message) { Log(LogLevel::Warning, message); }
void Logger::Error(std::string_view message) { Log(LogLevel::Error, message); }

std::vector<LogEntry> Logger::Snapshot() {
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_entries;
}

void Logger::Clear() {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_entries.clear();
}

} // namespace lego