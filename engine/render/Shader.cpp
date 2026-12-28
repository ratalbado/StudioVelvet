#include "engine/render/Shader.hpp"

#include <utility>
#include <vector>

#include <glm/gtc/type_ptr.hpp>

#include "engine/core/Log.hpp"

namespace velvet {

Shader& Shader::operator=(Shader&& other) noexcept {
    std::swap(m_program, other.m_program);
    std::swap(m_locations, other.m_locations);
    return *this;
}

bool Shader::Compile(const std::string& vert, const std::string& frag, const std::string& label, std::string* error) {
    const auto fail = [&](const char* what, const std::string& log) {
        const std::string text = "Shader " + std::string(what) + " error [" + label + "]: " + log;
        if (error) *error = text; else Logger::Error(text);
    };
    const auto stage = [&](GLenum type, const std::string& source, const char* name) -> GLuint {
        const GLuint s = glCreateShader(type);
        const char* text = source.c_str();
        glShaderSource(s, 1, &text, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (ok) return s;
        std::string log(4096, '\0');
        GLsizei length = 0;
        glGetShaderInfoLog(s, static_cast<GLsizei>(log.size()), &length, log.data());
        log.resize(static_cast<size_t>(length));
        fail(name, log);
        glDeleteShader(s);
        return 0;
    };

    const GLuint vs = stage(GL_VERTEX_SHADER, vert, "vertex");
    const GLuint fs = vs ? stage(GL_FRAGMENT_SHADER, frag, "fragment") : 0;
    GLuint program = 0;
    if (vs && fs) {
        program = glCreateProgram();
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glLinkProgram(program);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) {
            std::string log(4096, '\0');
            GLsizei length = 0;
            glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), &length, log.data());
            log.resize(static_cast<size_t>(length));
            fail("link", log);
            glDeleteProgram(program);
            program = 0;
        }
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    if (!program) return false;

    Destroy();
    m_program = program;
    GLint count = 0, longest = 0;
    glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &count);
    glGetProgramiv(program, GL_ACTIVE_UNIFORM_MAX_LENGTH, &longest);
    std::vector<char> name(static_cast<size_t>(longest) + 1);
    for (GLint i = 0; i < count; ++i) {
        GLsizei length = 0;
        GLint size = 0;
        GLenum type = 0;
        glGetActiveUniform(program, static_cast<GLuint>(i), static_cast<GLsizei>(name.size()), &length, &size, &type, name.data());
        const GLint location = glGetUniformLocation(program, name.data());
        if (location < 0) continue; // Lives in a uniform block
        std::string key(name.data(), static_cast<size_t>(length));
        if (key.ends_with("[0]")) key.resize(key.size() - 3);
        m_locations.emplace(std::move(key), location);
    }
    return true;
}

void Shader::Destroy() {
    if (m_program) glDeleteProgram(m_program);
    m_program = 0;
    m_locations.clear();
}

GLint Shader::Location(std::string_view name) const {
    const auto it = m_locations.find(name);
    return it == m_locations.end() ? -1 : it->second;
}

void Shader::Set(std::string_view name, float v) const            { if (const GLint l = Location(name); l >= 0) glUniform1f(l, v); }
void Shader::Set(std::string_view name, int v) const              { if (const GLint l = Location(name); l >= 0) glUniform1i(l, v); }
void Shader::Set(std::string_view name, unsigned v) const         { if (const GLint l = Location(name); l >= 0) glUniform1ui(l, v); }
void Shader::Set(std::string_view name, const glm::vec2& v) const { if (const GLint l = Location(name); l >= 0) glUniform2fv(l, 1, glm::value_ptr(v)); }
void Shader::Set(std::string_view name, const glm::vec3& v) const { if (const GLint l = Location(name); l >= 0) glUniform3fv(l, 1, glm::value_ptr(v)); }
void Shader::Set(std::string_view name, const glm::vec4& v) const { if (const GLint l = Location(name); l >= 0) glUniform4fv(l, 1, glm::value_ptr(v)); }
void Shader::Set(std::string_view name, const glm::mat3& v) const { if (const GLint l = Location(name); l >= 0) glUniformMatrix3fv(l, 1, GL_FALSE, glm::value_ptr(v)); }
void Shader::Set(std::string_view name, const glm::mat4& v) const { if (const GLint l = Location(name); l >= 0) glUniformMatrix4fv(l, 1, GL_FALSE, glm::value_ptr(v)); }
void Shader::Set(std::string_view name, const glm::mat4* v, int count) const {
    if (const GLint l = Location(name); l >= 0 && count > 0) glUniformMatrix4fv(l, count, GL_FALSE, glm::value_ptr(v[0]));
}

} // namespace velvet
