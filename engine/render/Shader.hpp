#pragma once

#include <string>
#include <string_view>
#include <unordered_map>

#include <glad/gl.h>
#include <glm/glm.hpp>

namespace velvet {

// A linked GLSL program. Every uniform location is read once after linking, so nothing
// asks the driver for a location while drawing.
class Shader {
public:
    Shader() = default;
    ~Shader() { Destroy(); }
    Shader(Shader&& other) noexcept { *this = std::move(other); }
    Shader& operator=(Shader&& other) noexcept;
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    // On failure the old program stays, the log goes to `error` if given and to the Output otherwise.
    bool Compile(const std::string& vert, const std::string& frag, const std::string& label, std::string* error = nullptr);
    void Destroy();

    explicit operator bool() const { return m_program != 0; }
    GLuint Id() const { return m_program; }
    void Use() const { glUseProgram(m_program); }

    GLint Location(std::string_view name) const; // -1 if the shader does not use it
    bool Has(std::string_view name) const { return Location(name) >= 0; }

    // The program must be in use
    void Set(std::string_view name, float v) const;
    void Set(std::string_view name, int v) const;
    void Set(std::string_view name, unsigned v) const;
    void Set(std::string_view name, bool v) const { Set(name, v ? 1 : 0); }
    void Set(std::string_view name, const glm::vec2& v) const;
    void Set(std::string_view name, const glm::vec3& v) const;
    void Set(std::string_view name, const glm::vec4& v) const;
    void Set(std::string_view name, const glm::mat3& v) const;
    void Set(std::string_view name, const glm::mat4& v) const;
    void Set(std::string_view name, const glm::mat4* v, int count) const;

private:
    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    GLuint m_program = 0;
    std::unordered_map<std::string, GLint, Hash, std::equal_to<>> m_locations;
};

} // namespace velvet
