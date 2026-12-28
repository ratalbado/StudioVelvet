#include "editor/ui/CodeColors.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace velvet {

namespace {

bool IsNameStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool IsName(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsKeyword(std::string_view word, CodeLanguage language) {
    static const std::unordered_set<std::string_view> luau = {
        "and", "break", "continue", "do", "else", "elseif", "end", "export", "false", "for", "function", "if", "in", "local", "nil",
        "not", "or", "repeat", "return", "self", "then", "true", "type", "until", "while"};
    static const std::unordered_set<std::string_view> shader = {
        "attribute", "bool", "break", "case", "const", "continue", "default", "discard", "do", "else", "false", "flat", "float", "for", "highp", "if",
        "in", "inout", "int", "layout", "lowp", "mat2", "mat3", "mat4", "mediump", "out", "precision", "return", "sampler2D", "sampler2DShadow",
        "samplerCube", "struct", "switch", "true", "uint", "uniform", "varying", "vec2", "vec3", "vec4", "ivec2", "ivec3", "ivec4", "void", "while"};
    if (language == CodeLanguage::Luau) return luau.contains(word);
    if (language == CodeLanguage::Shader) return shader.contains(word);
    return word == "true" || word == "false" || word == "null";
}

} // namespace

CodeLanguage LanguageOf(const std::string& path) {
    std::string s = path;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto is = [&](std::initializer_list<const char*> extensions) { return std::any_of(extensions.begin(), extensions.end(), [&](const char* e) { return s.ends_with(e); }); };
    if (is({".lua", ".luau"})) return CodeLanguage::Luau;
    if (is({".vert", ".frag", ".glsl"})) return CodeLanguage::Shader;
    if (is({".rml", ".xml", ".html"})) return CodeLanguage::Markup;
    if (is({".rcss", ".css", ".json"})) return CodeLanguage::Style;
    return CodeLanguage::Plain;
}

void ColorCode(std::string_view code, CodeLanguage language, const std::function<void(size_t, size_t, ThemeColor)>& token) {
    const size_t size = code.size();
    size_t plain = 0; // Ordinary text not handed over yet
    auto emit = [&](size_t from, size_t to, ThemeColor color) { // Split at line breaks
        while (from < to) {
            const size_t line = std::min(code.find('\n', from), to);
            if (line > from) token(from, line, color);
            from = line + 1;
        }
    };
    auto add = [&](size_t from, size_t to, ThemeColor color) { emit(plain, from, ThemeColor::Text); emit(from, to, color); plain = to; };
    auto starts = [&](size_t at, std::string_view what) { return code.compare(at, what.size(), what) == 0; };
    auto until = [&](size_t from, std::string_view what) { const size_t at = code.find(what, from); return at == std::string_view::npos ? size : at + what.size(); };
    // [[ or [==[ : the end of the long text that starts here, 0 if there is none
    auto longText = [&](size_t at) -> size_t {
        if (at >= size || code[at] != '[') return 0;
        size_t level = at + 1;
        while (level < size && code[level] == '=') ++level;
        if (level >= size || code[level] != '[') return 0;
        return until(level + 1, "]" + std::string(level - at - 1, '=') + "]");
    };

    bool inTag = false; // Markup: between < and >
    for (size_t i = 0; i < size;) {
        const char c = code[i];
        size_t end = 0;
        if (language == CodeLanguage::Plain) break;

        // Comments
        if (language == CodeLanguage::Luau && starts(i, "--")) {
            end = longText(i + 2);
            if (end == 0) end = std::min(code.find('\n', i), size);
        } else if (language == CodeLanguage::Shader && starts(i, "//")) {
            end = std::min(code.find('\n', i), size);
        } else if ((language == CodeLanguage::Shader || language == CodeLanguage::Style) && starts(i, "/*")) {
            end = until(i + 2, "*/");
        } else if (language == CodeLanguage::Markup && starts(i, "<!--")) {
            end = until(i + 4, "-->");
        }
        if (end) { add(i, end, ThemeColor::CodeComment); i = end; continue; }

        if (language == CodeLanguage::Markup) {
            if (c == '<') inTag = true;
            if (c == '>') inTag = false;
            if (c == '<' || (c == '/' && i > 0 && code[i - 1] == '<')) {
                size_t name = i + 1;
                while (name < size && (IsName(code[name]) || code[name] == '-')) ++name;
                if (name > i + 1) { add(i + 1, name, ThemeColor::CodeKeyword); i = name; continue; }
            }
            if (!inTag) { ++i; continue; }
        }

        // Text in quotes
        if (c == '"' || c == '\'' || (c == '`' && language == CodeLanguage::Luau)) {
            end = i + 1;
            while (end < size && code[end] != c && code[end] != '\n') end += code[end] == '\\' && end + 1 < size ? 2 : 1;
            end = std::min(end < size && code[end] == c ? end + 1 : end, size);
            add(i, end, ThemeColor::CodeString);
            i = end;
            continue;
        }
        if (language == CodeLanguage::Luau && c == '[' && (end = longText(i)) != 0) { add(i, end, ThemeColor::CodeString); i = end; continue; }

        // Colors like #ff8800, and #version in shaders
        if (c == '#' && i + 1 < size && std::isalnum(static_cast<unsigned char>(code[i + 1])) && language != CodeLanguage::Luau) {
            end = i + 1;
            while (end < size && IsName(code[end])) ++end;
            add(i, end, language == CodeLanguage::Shader ? ThemeColor::CodeKeyword : ThemeColor::CodeNumber);
            i = end;
            continue;
        }
        if (IsDigit(c) || (c == '.' && i + 1 < size && IsDigit(code[i + 1]) && (i == 0 || code[i - 1] != '.'))) {
            end = i + 1;
            while (end < size && (IsName(code[end]) || (code[end] == '.' && (end + 1 >= size || code[end + 1] != '.')) ||
                                  ((code[end] == '-' || code[end] == '+') && (code[end - 1] == 'e' || code[end - 1] == 'E') && !starts(i, "0x")))) ++end;
            add(i, end, ThemeColor::CodeNumber);
            i = end;
            continue;
        }
        if (IsNameStart(c)) {
            end = i + 1;
            while (end < size && (IsName(code[end]) || (code[end] == '-' && language == CodeLanguage::Style))) ++end;
            const std::string_view word = code.substr(i, end - i);
            size_t next = end;
            while (next < size && (code[next] == ' ' || code[next] == '\t')) ++next;
            const bool member = i > 0 && (code[i - 1] == '.' || code[i - 1] == ':') && language != CodeLanguage::Style;
            if (!member && IsKeyword(word, language)) add(i, end, ThemeColor::CodeKeyword);
            else if (next < size && code[next] == '(' && language != CodeLanguage::Markup) add(i, end, ThemeColor::CodeFunction);
            else if (next < size && code[next] == ':' && language == CodeLanguage::Style) add(i, end, ThemeColor::CodeFunction);
            else if (language == CodeLanguage::Markup) add(i, end, ThemeColor::CodeFunction); // Attributes
            i = end;
            continue;
        }
        ++i;
    }
    emit(plain, size, ThemeColor::Text);
}

} // namespace velvet
