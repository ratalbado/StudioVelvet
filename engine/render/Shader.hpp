#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

#include <glad/gl.h>
#include <glm/glm.hpp>

namespace velvet {

// A GLSL program. Every uniform location is read once after linking, so nothing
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

    // The same for a shader that is known to be right, without waiting: the driver works on several at
    // once, which makes the first start of a game several times faster. Whatever needs the program first
    // waits for it. `setup` runs once it is there, with the program in use.
    void Start(const std::string& vert, const std::string& frag, const std::string& label, std::function<void(const Shader&)> setup = {});
    static bool FinishAll(); // Waits for every started one. False if one of them does not work.

    void Destroy();

    explicit operator bool() const { return m_program != 0 || m_build; } // Also while it is being made
    GLuint Id() const { Finish(); return m_program; }
    void Use() const { Finish(); glUseProgram(m_program); }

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
    struct Build;
    void Finish() const { if (m_build) FinishBuild(); }
    void FinishBuild() const;
    void ReadLocations() const;

    mutable GLuint m_program = 0;
    mutable std::unordered_map<std::string, GLint, Hash, std::equal_to<>> m_locations;
    mutable std::shared_ptr<Build> m_build;
};

} // namespace velvet
