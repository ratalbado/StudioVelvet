#include "engine/render/MaterialTextures.hpp"

#include "engine/render/TextureFilter.hpp"

namespace velvet {

namespace {

#include "engine/render/MaterialBake.inl"

const char* const kVert = R"GLSL(#version 330 core
out vec2 vUV;
void main() {
    vUV = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(vUV * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

GLuint Tile(int size, GLenum format, GLenum type) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), size, size, 0, GL_RGBA, type, nullptr);
    for (const GLenum axis : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, axis, GL_REPEAT);
    for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
    return texture;
}

} // namespace

void MaterialTextures::Shutdown() {
    for (auto& [pattern, set] : m_sets) if (set.relief) { glDeleteTextures(1, &set.relief); glDeleteTextures(1, &set.detail); }
    m_sets.clear();
    m_finish.Destroy();
}

const MaterialTextures::Set& MaterialTextures::Get(MaterialPattern pattern, int size) {
    if (size > m_size) { // A higher quality was chosen. A lower one keeps what is there.
        const auto shape = m_sets;
        for (const auto& [key, set] : shape) if (set.relief) { glDeleteTextures(1, &set.relief); glDeleteTextures(1, &set.detail); }
        m_sets.clear();
        m_size = size;
    }
    const auto [it, isNew] = m_sets.try_emplace(static_cast<int>(pattern));
    if (isNew) Make(it->second, pattern, m_size);
    return it->second;
}

void MaterialTextures::Make(Set& set, MaterialPattern pattern, int size) {
    using P = MaterialPattern;
    struct Size { P pattern; glm::vec2 tile; float depth; };
    static constexpr Size kSizes[] = {
        {P::Smooth, {2.0f, 2.0f}, 0.004f}, {P::Foliage, {1.6f, 1.6f}, 0.05f}, {P::Sand, {2.4f, 2.4f}, 0.045f}, {P::Dirt, {2.6f, 2.6f}, 0.09f},
        {P::Stone, {3.0f, 3.0f}, 0.07f}, {P::Wood, {0.9f, 2.4f}, 0.005f}, {P::Fabric, {0.5f, 0.5f}, 0.006f}, {P::Marble, {4.0f, 4.0f}, 0.0f},
        {P::Brick, {2.48f, 1.92f}, 0.022f}, {P::Snow, {4.0f, 4.0f}, 0.12f}, {P::Concrete, {4.0f, 4.0f}, 0.012f}, {P::Rock, {4.5f, 4.5f}, 0.28f},
        {P::Planks, {1.52f, 3.0f}, 0.018f}, {P::Cobble, {1.8f, 1.8f}, 0.05f}, {P::Plate, {0.8f, 0.8f}, 0.008f}, {P::Rust, {2.5f, 2.5f}, 0.010f},
        {P::Asphalt, {2.0f, 2.0f}, 0.012f}, {P::Granite, {0.9f, 0.9f}, 0.0f}};
    const Size* info = nullptr;
    for (const Size& s : kSizes) if (s.pattern == pattern) info = &s;
    if (!info) return;
    if (!m_finish && !m_finish.Compile(kVert, kBakeFinish, "MaterialFinish")) return;
    // Only the part for this one: all of them together take the driver several seconds
    std::string source = std::string(kBakeNoise) + kBakeShapes;
    const std::string kind = "uniform int uKind;";
    source.replace(source.find(kind), kind.size(), "const int uKind = " + std::to_string(static_cast<int>(pattern)) + ";");
    Shader shapes;
    if (!shapes.Compile(kVert, source, "MaterialShape")) return;

    glActiveTexture(GL_TEXTURE0);
    GLuint fbo[2]{}, vao = 0;
    const GLuint shape = Tile(size, GL_RGBA16F, GL_FLOAT), gloss = Tile(size, GL_RGBA8, GL_UNSIGNED_BYTE);
    set.relief = Tile(size, GL_RGBA8, GL_UNSIGNED_BYTE);
    set.detail = Tile(size, GL_RGBA8, GL_UNSIGNED_BYTE);
    set.tile = info->tile;
    set.depth = info->depth;
    glGenFramebuffers(2, fbo);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glViewport(0, 0, size, size);
    const auto draw = [](GLuint target, GLuint a, GLuint b) {
        constexpr GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, a, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, b, 0);
        glDrawBuffers(2, both);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    };
    shapes.Use();
    draw(fbo[0], shape, gloss);

    glBindTexture(GL_TEXTURE_2D, shape);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, gloss);
    glActiveTexture(GL_TEXTURE0);
    m_finish.Use();
    m_finish.Set("uShape", 0);
    m_finish.Set("uGloss", 1);
    m_finish.Set("uSteep", glm::vec2(info->depth) / info->tile);
    draw(fbo[1], set.relief, set.detail);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (const GLuint texture : {set.relief, set.detail}) {
        glBindTexture(GL_TEXTURE_2D, texture);
        glGenerateMipmap(GL_TEXTURE_2D);
        FilterSurfaceTexture(8);
    }
    glDeleteFramebuffers(2, fbo);
    glDeleteTextures(1, &shape);
    glDeleteTextures(1, &gloss);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    glEnable(GL_DEPTH_TEST);
}

} // namespace velvet
