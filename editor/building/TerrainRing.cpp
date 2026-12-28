#include "editor/building/TerrainRing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "engine/render/RenderStats.hpp"

namespace velvet {

namespace {

constexpr const char* kVert = R"GLSL(#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aLook;
uniform mat4 uViewProj;
out vec2 vLook;
void main() { vLook = aLook; gl_Position = uViewProj * vec4(aPosition, 1.0); }
)GLSL";
constexpr const char* kFrag = R"GLSL(#version 330 core
layout(location = 0) out vec4 oColor;
in vec2 vLook; // Across the line -1..1, brightness
uniform vec3 uColor;
uniform float uAmount;
void main() {
    float d = abs(vLook.x);
    float core = 1.0 - smoothstep(0.12, 0.22, d), glow = (1.0 - d) * (1.0 - d) * 0.6;
    float cover = max(core, glow) * vLook.y * uAmount; // Covers what is behind it: only added, it would be white on bright grass
    oColor = vec4(mix(uColor * 0.75, mix(uColor, vec3(1.0), 0.12) * 1.5, core) * cover, cover);
}
)GLSL";

} // namespace

void TerrainRing::Destroy() {
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    if (m_buffer) glDeleteBuffers(1, &m_buffer);
    m_vao = m_buffer = 0;
    m_shader.Destroy();
}

void TerrainRing::AddCircle(const TerrainSurface& surface, const glm::vec3& cameraPos, const glm::vec2& center, float radius, float pixels, float light) {
    const int steps = std::clamp(static_cast<int>(radius * 6.2832f / (surface.cell * 0.5f)), 48, 512);
    const auto point = [&](const glm::vec2& direction, float r) {
        const glm::vec2 p = center + direction * r;
        glm::vec3 at(p.x, surface.HeightAt(p.x, p.y), p.y);
        return at + (cameraPos - at) * 0.004f; // In front of the ground, also where that is drawn with less detail
    };
    // Like one strip, but as triangles so that several circles fit in one draw
    std::array<Vertex, 2> last{};
    for (int i = 0; i <= steps; ++i) {
        const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(steps);
        const glm::vec2 direction(std::cos(angle), std::sin(angle)), on = center + direction * radius;
        const float width = pixels * std::max(glm::distance(cameraPos, glm::vec3(on.x, surface.HeightAt(on.x, on.y), on.y)), 1.0f);
        const bool inside = surface.Contains(on.x, on.y);
        const std::array<Vertex, 2> now{Vertex{point(direction, std::max(radius - width, 0.0f)), -1.0f, inside ? light : 0.0f},
                                        Vertex{point(direction, radius + width), 1.0f, inside ? light : 0.0f}};
        if (i) m_vertices.insert(m_vertices.end(), {last[0], last[1], now[1], last[0], now[1], now[0]});
        last = now;
    }
}

void TerrainRing::Draw(const glm::mat4& viewProj, const glm::vec3& cameraPos, const TerrainSurface& surface,
                       const glm::vec2& center, float radius, float half, const glm::vec3& color) {
    if (!surface) return;
    if (!m_vao) {
        if (!m_shader.Compile(kVert, kFrag, "terrain brush")) return;
        glGenVertexArrays(1, &m_vao);
        glGenBuffers(1, &m_buffer);
        glBindVertexArray(m_vao);
        glBindBuffer(GL_ARRAY_BUFFER, m_buffer);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<const void*>(offsetof(Vertex, across)));
    }
    m_vertices.clear();
    AddCircle(surface, cameraPos, center, radius, 0.014f, 1.0f);
    if (half > 0.0f && half < radius * 0.97f) AddCircle(surface, cameraPos, center, half, 0.007f, 0.45f);
    AddCircle(surface, cameraPos, center, 0.0f, 0.007f, 0.9f); // A dot in the middle

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_buffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_vertices.size() * sizeof(Vertex)), m_vertices.data(), GL_STREAM_DRAW);
    m_shader.Use();
    m_shader.Set("uViewProj", viewProj);
    glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnablei(GL_BLEND, 0);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    const GLsizei count = static_cast<GLsizei>(m_vertices.size());
    glDepthFunc(GL_GREATER); // Faint behind hills and under water
    m_shader.Set("uColor", color);
    m_shader.Set("uAmount", 0.5f);
    glDrawArrays(GL_TRIANGLES, 0, count);
    glDepthFunc(GL_LEQUAL);
    m_shader.Set("uAmount", 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, count);
    for (int i = 0; i < 2; ++i) FrameStats().Draw(count / 3);

    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glDisablei(GL_BLEND, 0);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(0);
}

} // namespace velvet
