#pragma once

// Shared zero-dependency JSON DOM. Header-only, so it needs no CMake entry.

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

namespace velvet {

struct JsonValue {
    enum class Kind { Null, Bool, Number, String, Array, Object };

    Kind kind = Kind::Null;
    bool boolean = false;
    double num = 0.0;
    std::string str;
    std::vector<JsonValue> arr;                          // Array elements
    std::vector<std::pair<std::string, JsonValue>> obj;  // Object members, in file order

    // Returns nullptr when this is not an object or the key is missing.
    const JsonValue* Get(const std::string& key) const {
        if (kind != Kind::Object) return nullptr;
        for (const auto& member : obj) {
            if (member.first == key) return &member.second;
        }
        return nullptr;
    }

    // Each accessor returns the fallback when the value has the wrong type.
    bool AsBool(bool fallback) const {
        if (kind == Kind::Bool) return boolean;
        if (kind == Kind::Number) return num != 0.0;
        return fallback;
    }
    float AsFloat(float fallback) const {
        return kind == Kind::Number ? static_cast<float>(num) : fallback;
    }
    double AsDouble(double fallback) const {
        return kind == Kind::Number ? num : fallback;
    }
    int AsInt(int fallback) const {
        if (kind != Kind::Number || !(num >= -2147483648.0 && num <= 2147483647.0)) return fallback;
        return static_cast<int>(num);
    }
    std::string AsStr(const std::string& fallback) const {
        return kind == Kind::String ? str : fallback;
    }
    glm::vec2 AsVec2(const glm::vec2& fallback) const {
        if (!IsNumberArray(2)) return fallback;
        return {arr[0].AsFloat(0.0f), arr[1].AsFloat(0.0f)};
    }
    glm::vec3 AsVec3(const glm::vec3& fallback) const {
        if (!IsNumberArray(3)) return fallback;
        return {arr[0].AsFloat(0.0f), arr[1].AsFloat(0.0f), arr[2].AsFloat(0.0f)};
    }
    glm::vec4 AsVec4(const glm::vec4& fallback) const {
        if (!IsNumberArray(4)) return fallback;
        return {arr[0].AsFloat(0.0f), arr[1].AsFloat(0.0f), arr[2].AsFloat(0.0f), arr[3].AsFloat(0.0f)};
    }

private:
    bool IsNumberArray(size_t count) const {
        if (kind != Kind::Array || arr.size() < count) return false;
        for (size_t i = 0; i < count; ++i) {
            if (arr[i].kind != Kind::Number) return false;
        }
        return true;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : m_text(text) {}

    // Returns false on malformed input, including extra text after the value.
    bool Parse(JsonValue& out) {
        m_pos = 0;
        if (m_text.compare(0, 3, "\xEF\xBB\xBF") == 0) m_pos = 3;  // UTF-8 BOM
        if (!ParseValue(out, 0)) return false;
        SkipSpace();
        return m_pos == m_text.size();
    }

private:
    static constexpr int kMaxDepth = 512;

    std::string m_text;
    size_t m_pos = 0;

    void SkipSpace() {
        while (m_pos < m_text.size()) {
            const char c = m_text[m_pos];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++m_pos;
        }
    }
    bool Consume(char expected) {
        SkipSpace();
        if (m_pos >= m_text.size() || m_text[m_pos] != expected) return false;
        ++m_pos;
        return true;
    }
    bool ConsumeWord(const char* word) {
        const std::string expected(word);
        if (m_text.compare(m_pos, expected.size(), expected) != 0) return false;
        m_pos += expected.size();
        return true;
    }

    bool ParseValue(JsonValue& out, int depth) {
        if (depth > kMaxDepth) return false;
        out = JsonValue{};
        SkipSpace();
        if (m_pos >= m_text.size()) return false;
        switch (m_text[m_pos]) {
            case '{': return ParseObject(out, depth);
            case '[': return ParseArray(out, depth);
            case '"':
                out.kind = JsonValue::Kind::String;
                return ParseString(out.str);
            case 't':
                out.kind = JsonValue::Kind::Bool;
                out.boolean = true;
                return ConsumeWord("true");
            case 'f':
                out.kind = JsonValue::Kind::Bool;
                return ConsumeWord("false");
            case 'n': return ConsumeWord("null");
            default: return ParseNumber(out);
        }
    }

    bool ParseObject(JsonValue& out, int depth) {
        out.kind = JsonValue::Kind::Object;
        ++m_pos;  // '{'
        if (Consume('}')) return true;
        do {
            SkipSpace();
            std::string key;
            if (!ParseString(key) || !Consume(':')) return false;
            JsonValue value;
            if (!ParseValue(value, depth + 1)) return false;
            out.obj.emplace_back(std::move(key), std::move(value));
        } while (Consume(','));
        return Consume('}');
    }

    bool ParseArray(JsonValue& out, int depth) {
        out.kind = JsonValue::Kind::Array;
        ++m_pos;  // '['
        if (Consume(']')) return true;
        do {
            JsonValue value;
            if (!ParseValue(value, depth + 1)) return false;
            out.arr.push_back(std::move(value));
        } while (Consume(','));
        return Consume(']');
    }

    bool ParseNumber(JsonValue& out) {
        const char first = m_text[m_pos];
        if (first != '-' && (first < '0' || first > '9')) return false;
        const char* begin = m_text.c_str() + m_pos;
        char* end = nullptr;
        out.num = std::strtod(begin, &end);
        if (end == begin) return false;
        out.kind = JsonValue::Kind::Number;
        m_pos += static_cast<size_t>(end - begin);
        return true;
    }

    bool ParseHex4(unsigned& out) {
        if (m_pos + 4 > m_text.size()) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_text[m_pos++];
            unsigned digit = 0;
            if (c >= '0' && c <= '9') digit = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') digit = static_cast<unsigned>(c - 'a') + 10u;
            else if (c >= 'A' && c <= 'F') digit = static_cast<unsigned>(c - 'A') + 10u;
            else return false;
            out = out * 16u + digit;
        }
        return true;
    }

    static void AppendUtf8(std::string& out, unsigned code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    bool ParseUnicodeEscape(std::string& out) {
        unsigned code = 0;
        if (!ParseHex4(code)) return false;
        if (code >= 0xDC00 && code <= 0xDFFF) return false;
        if (code >= 0xD800 && code <= 0xDBFF) {  // surrogate pair
            unsigned low = 0;
            if (!ConsumeWord("\\u") || !ParseHex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        }
        AppendUtf8(out, code);
        return true;
    }

    bool ParseString(std::string& out) {
        if (m_pos >= m_text.size() || m_text[m_pos] != '"') return false;
        ++m_pos;
        out.clear();
        while (m_pos < m_text.size()) {
            const char c = m_text[m_pos++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (m_pos >= m_text.size()) return false;
            switch (m_text[m_pos++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u':
                    if (!ParseUnicodeEscape(out)) return false;
                    break;
                default: return false;
            }
        }
        return false;  // missing closing quote
    }
};

// Shortest text that reads back as exactly the same float/double. JSON has no NaN/Infinity, so those become 0.
inline std::string JsonNumber(float v) {
    if (!std::isfinite(v)) return "0";
    char buf[32];
    const auto result = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, result.ptr);
}

inline std::string JsonNumber(double v) {
    if (!std::isfinite(v)) return "0";
    char buf[48];
    const auto result = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, result.ptr);
}

// Returns the string as a complete JSON literal, including the surrounding quotes.
inline std::string JsonEscape(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
    return out;
}

} // namespace velvet
