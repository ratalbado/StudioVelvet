#include "engine/core/Paths.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>
#include <system_error>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#elif defined(__APPLE__)
    #include <mach-o/dyld.h>
#endif

namespace velvet {

std::filesystem::path GetExecutableDir() {
#ifdef _WIN32
    std::wstring buf(512, L'\0');
    while (true) {
        DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) return std::filesystem::current_path();
        if (len < buf.size()) { buf.resize(len); break; }
        buf.resize(buf.size() * 2);
    }
    return std::filesystem::path(buf).parent_path();
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) != 0) return std::filesystem::current_path();
    return std::filesystem::path(buf).parent_path();
#else
    std::error_code ec;
    std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::current_path() : exe.parent_path();
#endif
}

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string s = path.generic_u8string();
    return std::string(s.begin(), s.end());
}

namespace {

// Names like "con" or "nul.txt" open a device on Windows instead of a file
bool IsDeviceName(const std::string& part) {
    std::string stem = part.substr(0, part.find('.'));
    for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") return true;
    return stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && std::isdigit(static_cast<unsigned char>(stem[3]));
}

} // namespace

std::optional<std::filesystem::path> ResolveInside(const std::filesystem::path& root, const std::string& relative) {
    std::string text = relative;
    std::replace(text.begin(), text.end(), '\\', '/');
    if (text.empty() || text.size() > 1024 || text.front() == '/') return std::nullopt;

    std::istringstream parts(text);
    std::string part, clean;
    while (std::getline(parts, part, '/')) {
        if (part.empty() || part == ".") continue;
        if (part == ".." || part.back() == ' ' || part.back() == '.' || IsDeviceName(part)) return std::nullopt;
        for (const char c : part) {
            if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"|?*").find(c) != std::string_view::npos) return std::nullopt;
        }
        clean += (clean.empty() ? "" : "/") + part;
    }
    if (clean.empty()) return std::nullopt;

    try {
        std::error_code ec;
        const std::filesystem::path base = std::filesystem::weakly_canonical(root, ec);
        const std::filesystem::path full = base / PathFromUtf8(clean);
        const std::filesystem::path real = std::filesystem::weakly_canonical(full, ec); // Follows links
        if (ec) return std::nullopt;
        const std::filesystem::path inside = real.lexically_relative(base);
        if (inside.empty() || *inside.begin() == "..") return std::nullopt;
        return full;
    } catch (const std::system_error&) { // Not valid UTF-8
        return std::nullopt;
    }
}

bool ReadFile(const std::filesystem::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool RenameFile(const std::filesystem::path& from, const std::filesystem::path& to) {
    for (int attempt = 0; ; ++attempt) {
        std::error_code ec, existsError;
        std::filesystem::rename(from, to, ec);
        if (!ec) return true;
        if (attempt == 25 || !std::filesystem::exists(from, existsError)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

bool WriteFileAtomic(const std::filesystem::path& path, const std::string& data) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path temp = path;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary);
        out << data;
        out.close();
        if (!out) { std::filesystem::remove(temp, ec); return false; }
    }
    if (RenameFile(temp, path)) return true;
    std::filesystem::remove(temp, ec);
    return false;
}

} // namespace velvet
