#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace velvet {

using Sha256Hash = std::array<uint8_t, 32>;

class Sha256 {
public:
    Sha256();
    void Add(const void* data, size_t size);
    void Add(std::string_view text) { Add(text.data(), text.size()); }
    Sha256Hash Finish(); // Call once

private:
    void ProcessBlock(const uint8_t* block);

    std::array<uint32_t, 8> m_state;
    std::array<uint8_t, 64> m_buffer{};
    size_t   m_buffered = 0;
    uint64_t m_total = 0;
};

} // namespace velvet
