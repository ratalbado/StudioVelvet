#include "engine/render/Shader.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include <glm/gtc/type_ptr.hpp>

#include "engine/core/Log.hpp"

namespace velvet {

namespace {

std::vector<std::weak_ptr<void>> g_started; // Everything that Start has not finished yet

std::string Log(GLuint object, bool program) {
    std::string log(4096, '\0');
    GLsizei length = 0;
    if (program) glGetProgramInfoLog(object, static_cast<GLsizei>(log.size()), &length, log.data());
    else glGetShaderInfoLog(object, static_cast<GLsizei>(log.size()), &length, log.data());
    log.resize(static_cast<size_t>(length));
    return log;
}

GLuint Stage(GLenum type, const std::string& source) {
    const GLuint s = glCreateShader(type);
    const char* text = source.c_str();
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    return s;
}

} // namespace

// Asking the driver for any result makes it finish first, so nothing is asked before Result
struct Shader::Build {
    GLuint vertex = 0, fragment = 0, program = 0;
    std::string label;
    std::function<void(const Shader&)> setup;
    const Shader* owner = nullptr;

    Build(const std::string& vert, const std::string& frag, std::string name) : label(std::move(name)) {
        vertex = Stage(GL_VERTEX_SHADER, vert);
        fragment = Stage(GL_FRAGMENT_SHADER, frag);
        program = glCreateProgram();
        glAttachShader(program, vertex);
        glAttachShader(program, fragment);
        glLinkProgram(program);
    }
    ~Build() {
        glDeleteShader(vertex);
        glDeleteShader(fragment);
        if (program) glDeleteProgram(program);
    }

    GLuint Result(std::string* error) { // The program, now owned by the caller, or 0
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (ok) return std::exchange(program, 0);
        const char* what = "link";
        std::string log;
        for (const GLuint stage : {vertex, fragment}) {
            glGetShaderiv(stage, GL_COMPILE_STATUS, &ok);
            if (ok) continue;
            what = stage == vertex ? "vertex" : "fragment";
            log = Log(stage, false);
            break;
        }
        if (ok) log = Log(program, true);
        const std::string text = "Shader " + std::string(what) + " error [" + label + "]: " + log;
        if (error) *error = text; else Logger::Error(text);
        return 0;
    }
};

Shader& Shader::operator=(Shader&& other) noexcept {
    std::swap(m_program, other.m_program);
    std::swap(m_locations, other.m_locations);
    std::swap(m_build, other.m_build);
    if (m_build) m_build->owner = this;
    if (other.m_build) other.m_build->owner = &other;
    return *this;
}

bool Shader::Compile(const std::string& vert, const std::string& frag, const std::string& label, std::string* error) {
    const GLuint program = Build(vert, frag, label).Result(error);
    if (!program) return false;
    Destroy();
    m_program = program;
    ReadLocations();
    return true;
}

void Shader::Start(const std::string& vert, const std::string& frag, const std::string& label, std::function<void(const Shader&)> setup) {
    Destroy();
    m_build = std::make_shared<Build>(vert, frag, label);
    m_build->setup = std::move(setup);
    m_build->owner = this;
    std::erase_if(g_started, [](const std::weak_ptr<void>& s) { return s.expired(); });
    g_started.push_back(m_build);
}

void Shader::FinishBuild() const {
    const std::shared_ptr<Build> build = std::move(m_build); // From here on this is a finished shader
    m_build.reset();
    m_program = build->Result(nullptr);
    if (!m_program) return;
    ReadLocations();
    if (!build->setup) return;
    glUseProgram(m_program);
    build->setup(*this);
}

bool Shader::FinishAll() {
    bool ok = true;
    for (const std::weak_ptr<void>& started : std::exchange(g_started, {})) {
        const auto build = std::static_pointer_cast<Build>(started.lock());
        if (!build) continue; // Finished or gone
        const Shader* shader = build->owner;
        shader->Finish();
        ok &= shader->m_program != 0;
    }
    glUseProgram(0);
    return ok;
}

void Shader::ReadLocations() const {
    m_locations.clear();
    GLint count = 0, longest = 0;
    glGetProgramiv(m_program, GL_ACTIVE_UNIFORMS, &count);
    glGetProgramiv(m_program, GL_ACTIVE_UNIFORM_MAX_LENGTH, &longest);
    std::vector<char> name(static_cast<size_t>(longest) + 1);
    for (GLint i = 0; i < count; ++i) {
        GLsizei length = 0;
        GLint size = 0;
        GLenum type = 0;
        glGetActiveUniform(m_program, static_cast<GLuint>(i), static_cast<GLsizei>(name.size()), &length, &size, &type, name.data());
        const GLint location = glGetUniformLocation(m_program, name.data());
        if (location < 0) continue; // Lives in a uniform block
        std::string key(name.data(), static_cast<size_t>(length));
        if (key.ends_with("[0]")) key.resize(key.size() - 3);
        m_locations.emplace(std::move(key), location);
    }
}

void Shader::Destroy() {
    m_build.reset();
    if (m_program) glDeleteProgram(m_program);
    m_program = 0;
    m_locations.clear();
}

GLint Shader::Location(std::string_view name) const {
    Finish();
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
