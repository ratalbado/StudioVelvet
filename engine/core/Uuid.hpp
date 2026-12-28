#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace velvet {

// Random and never 0. Values below kFirstRandomUuid belong to the built-in services.
constexpr uint64_t kFirstRandomUuid = 1024;
uint64_t GenerateUuid();

// 16 hex digits. Kept as text in JSON, because a JSON number cannot hold every 64-bit value.
std::string UuidToString(uint64_t uuid);
std::optional<uint64_t> UuidFromString(const std::string& text);

} // namespace velvet
