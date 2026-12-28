#include "engine/core/Uuid.hpp"

#include <array>
#include <charconv>
#include <cstdio>
#include <random>

namespace velvet {

uint64_t GenerateUuid() {
    thread_local std::mt19937_64 engine = [] {
        std::random_device device;
        std::array<uint32_t, 8> words{};
        for (uint32_t& w : words) w = device();
        std::seed_seq seed(words.begin(), words.end());
        return std::mt19937_64(seed);
    }();
    uint64_t id = 0;
    while (id < kFirstRandomUuid) id = engine();
    return id;
}

std::string UuidToString(uint64_t uuid) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(uuid));
    return buf;
}

std::optional<uint64_t> UuidFromString(const std::string& text) {
    if (text.empty() || text.size() > 16) return std::nullopt;
    uint64_t value = 0;
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value, 16);
    if (result.ec != std::errc() || result.ptr != end) return std::nullopt;
    return value;
}

} // namespace velvet
