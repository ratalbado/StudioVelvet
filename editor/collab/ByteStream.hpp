#pragma once

// Little-endian binary messages. The reader never trusts lengths that came from the network:
// after any short or bad read, Ok() is false and every value reads as zero.

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace velvet {

using Bytes = std::vector<uint8_t>;

class ByteWriter {
public:
    template <typename T>
    ByteWriter& Number(T value) {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
        Raw(&value, sizeof(T));
        return *this;
    }
    ByteWriter& Bool(bool v) { return Number<uint8_t>(v ? 1 : 0); }
    ByteWriter& Text(const std::string& s) {
        Number(static_cast<uint32_t>(s.size()));
        Raw(s.data(), s.size());
        return *this;
    }
    ByteWriter& Vec3(const glm::vec3& v) { return Number(v.x).Number(v.y).Number(v.z); }
    ByteWriter& Quat(const glm::quat& q) { return Number(q.w).Number(q.x).Number(q.y).Number(q.z); }
    ByteWriter& Raw(const void* data, size_t size) {
        const auto* p = static_cast<const uint8_t*>(data);
        m_bytes.insert(m_bytes.end(), p, p + size);
        return *this;
    }
    size_t Size() const { return m_bytes.size(); }
    Bytes Take() { return std::move(m_bytes); }

private:
    Bytes m_bytes;
};

class ByteReader {
public:
    explicit ByteReader(std::span<const uint8_t> data) : m_data(data) {}

    template <typename T>
    T Number() {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
        T value{};
        Raw(&value, sizeof(T));
        return value;
    }
    bool Bool() { return Number<uint8_t>() != 0; }
    std::string Text(size_t maxSize) {
        const auto size = Number<uint32_t>();
        if (size > maxSize || size > Remaining()) { m_ok = false; return {}; }
        std::string s(reinterpret_cast<const char*>(m_data.data() + m_pos), size);
        m_pos += size;
        return s;
    }
    // Not-a-number would spread through the whole scene, so it counts as a bad message
    float Float() {
        const float v = Number<float>();
        if (!(v > -1e9f && v < 1e9f)) { m_ok = false; return 0.0f; }
        return v;
    }
    glm::vec3 Vec3() { const float x = Float(), y = Float(), z = Float(); return {x, y, z}; }
    glm::quat Quat() {
        const float w = Float(), x = Float(), y = Float(), z = Float();
        const glm::quat q(w, x, y, z);
        if (glm::dot(q, q) < 1e-8f) { m_ok = false; return {1.0f, 0.0f, 0.0f, 0.0f}; }
        return glm::normalize(q);
    }
    void Raw(void* out, size_t size) {
        if (!m_ok || size > Remaining()) { m_ok = false; std::memset(out, 0, size); return; }
        std::memcpy(out, m_data.data() + m_pos, size);
        m_pos += size;
    }
    std::span<const uint8_t> Rest() {
        const auto rest = m_data.subspan(m_pos);
        m_pos = m_data.size();
        return rest;
    }
    size_t Remaining() const { return m_data.size() - m_pos; }
    bool Ok() const { return m_ok; }

private:
    std::span<const uint8_t> m_data;
    size_t m_pos = 0;
    bool m_ok = true;
};

} // namespace velvet
