#include "engine/vfx/VfxRender.hpp"

#include <algorithm>
#include <utility>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <stb_image.h>
#include <glm/gtc/type_ptr.hpp>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/render/Frustum.hpp"
#include "engine/render/RenderStats.hpp"
#include "engine/render/ShaderLib.hpp"
#include "engine/render/TextureFilter.hpp"

namespace velvet::vfx {

namespace {

#include "engine/vfx/VfxShaders.inl"

enum Unit { kMain, kDepth, kNoise, kDistortion, kRamp, kScene, kUnitCount };

std::string VertexSource(bool strip) {
    return std::string("#version 330 core\n") + kVfxVertexOutputs + (strip ? kVfxStripVert : kVfxInstancedVert);
}

std::string FragmentSource(bool lit) {
    std::string text = "#version 330 core\n" + shaderlib::Blocks();
    // Every layer picks its own amount of cel shading, so the scene's setting gets another name
    text += "float SceneShadingBlend() { return uShadingBlend; }\nfloat gCel = 0.0;\n#define uShadingBlend gCel\n";
    // The contact shadows on the screen belong to what is behind the particles
    text += "vec4 VfxScreenInfo() { return vec4(0.0, uScreenInfo.yz, 0.0); }\n#define uScreenInfo VfxScreenInfo()\n";
    text += lit ? "#define VFX_LIT 1\n" : "#define VFX_LIT 0\n";
    return text + shaderlib::Surface() + kVfxFrag + kVfxFragMain;
}

void SetUnits(const Shader& p) {
    p.Use();
    p.Set("uMainTex", static_cast<int>(kMain));
    p.Set("uDepthTex", static_cast<int>(kDepth));
    p.Set("uNoiseTex", static_cast<int>(kNoise));
    p.Set("uDistortionTex", static_cast<int>(kDistortion));
    p.Set("uRampTex", static_cast<int>(kRamp));
    p.Set("uSceneTex", static_cast<int>(kScene));
}

void SetBlend(VfxBlendMode mode) { // The alpha of the target says how steady a pixel is, see Temporal.inl
    switch (mode) {
        case VfxBlendMode::Additive:      glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA); break;
        case VfxBlendMode::Alpha:
        case VfxBlendMode::Distortion:    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA); break;
        case VfxBlendMode::Premultiplied:
        case VfxBlendMode::SoftAdditive:  glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA); break;
        case VfxBlendMode::Multiply:      glBlendFuncSeparate(GL_ZERO, GL_SRC_COLOR, GL_ZERO, GL_ONE); break;
    }
}

// Puts everything back that Draw changes
class GlState {
public:
    GlState() {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &m_drawFbo);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &m_readFbo);
        glGetIntegerv(GL_CURRENT_PROGRAM, &m_program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &m_vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &m_arrayBuffer);
        glGetIntegerv(GL_UNIFORM_BUFFER_BINDING, &m_uniformBuffer);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &m_unit);
        for (int i = 0; i < kUnitCount; ++i) {
            glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + i));
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &m_textures[i]);
        }
        glGetIntegerv(GL_BLEND_SRC_RGB, &m_blend[0]);
        glGetIntegerv(GL_BLEND_DST_RGB, &m_blend[1]);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &m_blend[2]);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &m_blend[3]);
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &m_equation[0]);
        glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &m_equation[1]);
        glGetIntegerv(GL_DEPTH_FUNC, &m_depthFunc);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &m_depthMask);
        m_blending = glIsEnabled(GL_BLEND);
        m_depthTest = glIsEnabled(GL_DEPTH_TEST);
        m_cull = glIsEnabled(GL_CULL_FACE);
        if (m_drawFbo != 0) glGetBooleani_v(GL_COLOR_WRITEMASK, 1, m_idMask);
    }
    ~GlState() {
        const auto set = [](GLenum what, GLboolean on) { if (on) glEnable(what); else glDisable(what); };
        for (int i = 0; i < kUnitCount; ++i) {
            glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + i));
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(m_textures[i]));
        }
        glActiveTexture(static_cast<GLenum>(m_unit));
        glUseProgram(static_cast<GLuint>(m_program));
        glBindVertexArray(static_cast<GLuint>(m_vao));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(m_arrayBuffer));
        glBindBuffer(GL_UNIFORM_BUFFER, static_cast<GLuint>(m_uniformBuffer));
        glBlendFuncSeparate(static_cast<GLenum>(m_blend[0]), static_cast<GLenum>(m_blend[1]), static_cast<GLenum>(m_blend[2]), static_cast<GLenum>(m_blend[3]));
        glBlendEquationSeparate(static_cast<GLenum>(m_equation[0]), static_cast<GLenum>(m_equation[1]));
        glDepthFunc(static_cast<GLenum>(m_depthFunc));
        glDepthMask(m_depthMask);
        set(GL_BLEND, m_blending);
        set(GL_DEPTH_TEST, m_depthTest);
        set(GL_CULL_FACE, m_cull);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(m_readFbo));
        if (m_drawFbo != 0) glColorMaski(1, m_idMask[0], m_idMask[1], m_idMask[2], m_idMask[3]);
    }
    GLint DrawFbo() const { return m_drawFbo; }

private:
    GLint m_drawFbo = 0, m_readFbo = 0, m_program = 0, m_vao = 0, m_arrayBuffer = 0, m_uniformBuffer = 0, m_unit = GL_TEXTURE0;
    GLint m_textures[kUnitCount]{}, m_blend[4]{}, m_equation[2]{}, m_depthFunc = GL_LESS;
    GLboolean m_depthMask = GL_TRUE, m_blending = GL_FALSE, m_depthTest = GL_FALSE, m_cull = GL_FALSE;
    GLboolean m_idMask[4]{GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
};

// ------------------------------------------------------------- lightning noise ---

float Hash(int x, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + seed * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFFu) * (2.0f / 16777215.0f) - 1.0f;
}
float Noise(float x, uint32_t seed, bool sharp) {
    const float cell = std::floor(x);
    float f = x - cell;
    if (!sharp) f = f * f * (3.0f - 2.0f * f);
    return glm::mix(Hash(static_cast<int>(cell), seed), Hash(static_cast<int>(cell) + 1, seed), f);
}

} // namespace

// ---------------------------------------------------------------- resources ---

bool Renderer::Init() {
    for (const bool strip : {false, true}) for (const bool lit : {false, true}) BuiltIn(strip, lit); // Finished in the background

    glGenBuffers(1, &m_instanceVbo);
    glGenVertexArrays(1, &m_stripVao);
    glGenBuffers(1, &m_stripVbo);
    glGenBuffers(1, &m_stripEbo);
    glBindVertexArray(m_stripVao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_stripEbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_stripVbo);
    const auto attribute = [](GLuint at, GLint size, size_t offset) {
        glEnableVertexAttribArray(at);
        glVertexAttribPointer(at, size, GL_FLOAT, GL_FALSE, sizeof(StripVertex), reinterpret_cast<const void*>(offset));
    };
    attribute(0, 3, offsetof(StripVertex, pos));
    attribute(1, 2, offsetof(StripVertex, uv));
    attribute(2, 4, offsetof(StripVertex, color));
    attribute(3, 3, offsetof(StripVertex, ageDissolveSeed));
    attribute(4, 3, offsetof(StripVertex, side));
    glBindVertexArray(0);

    const uint32_t white = 0xFFFFFFFFu;
    glGenTextures(1, &m_white);
    glBindTexture(GL_TEXTURE_2D, m_white);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return true;
}

void Renderer::Shutdown() {
    if (!IsReady()) return;
    ForgetAsset("");
    for (auto& [name, m] : m_meshes) {
        glDeleteVertexArrays(1, &m.vao);
        glDeleteBuffers(1, &m.vbo);
        glDeleteBuffers(1, &m.ebo);
    }
    m_meshes.clear();
    m_custom.clear();
    for (GLuint* t : {&m_white, &m_sceneCopy, &m_fallbackCube}) { if (*t) glDeleteTextures(1, t); *t = 0; }
    for (GLuint* b : {&m_instanceVbo, &m_stripVbo, &m_stripEbo}) { if (*b) glDeleteBuffers(1, b); *b = 0; }
    if (m_stripVao) glDeleteVertexArrays(1, &m_stripVao);
    m_stripVao = 0;
    m_stripQuads = m_sceneW = m_sceneH = 0;
    for (auto& pair : m_programs) for (Shader& p : pair) p.Destroy();
    for (auto& pair : m_started) for (bool& started : pair) started = false;
}

void Renderer::ForgetAsset(const std::string& path) {
    for (auto it = m_textures.begin(); it != m_textures.end();) {
        if (!path.empty() && it->first != path) { ++it; continue; }
        if (it->second) glDeleteTextures(1, &it->second);
        it = m_textures.erase(it);
    }
    for (auto it = m_meshes.begin(); it != m_meshes.end();) {
        if (it->first.starts_with("__") || (!path.empty() && it->first != path)) { ++it; continue; }
        glDeleteVertexArrays(1, &it->second.vao);
        glDeleteBuffers(1, &it->second.vbo);
        glDeleteBuffers(1, &it->second.ebo);
        it = m_meshes.erase(it);
    }
    if (path.empty()) m_custom.clear();
    else if (const auto it = m_custom.find(path); it != m_custom.end()) it->second.tried[0] = it->second.tried[1] = false;
}

const Shader& Renderer::BuiltIn(bool strip, bool lit) {
    Shader& p = m_programs[strip][lit];
    if (!std::exchange(m_started[strip][lit], true)) {
        const std::string label = std::string("Particles") + (strip ? " (ribbon" : " (instanced") + (lit ? ", lit)" : ")");
        p.Start(VertexSource(strip), FragmentSource(lit), label, [](const Shader& s) {
            shaderlib::Attach(s);
            SetUnits(s);
        });
    }
    return p || !lit ? p : BuiltIn(strip, false);
}

const Shader* Renderer::Program(const VfxEmitterConfig& e, bool strip) {
    if (!e.customFragPath.empty()) {
        Custom& custom = m_custom[e.customFragPath];
        Shader& p = custom.shaders[strip];
        if (!custom.tried[strip]) {
            custom.tried[strip] = true;
            const std::filesystem::path& file = custom.file = PathFromUtf8(e.customFragPath);
            std::error_code ec;
            custom.modified = std::filesystem::last_write_time(file, ec);
            std::string text;
            if (!ReadFile(file, text)) Logger::Error("VFX shader not found: " + e.customFragPath);
            else if (p.Compile(VertexSource(strip), text, e.customFragPath)) { shaderlib::Attach(p); SetUnits(p); } // A mistake keeps the last one that worked
        }
        if (p) return &p;
    }
    const Shader& p = BuiltIn(strip, e.litParticles && e.blendMode != VfxBlendMode::Distortion && e.blendMode != VfxBlendMode::Multiply);
    return p ? &p : nullptr;
}

void Renderer::WatchCustomShaders() {
    const auto now = std::chrono::steady_clock::now();
    if (m_custom.empty() || now < m_nextWatch) return;
    m_nextWatch = now + std::chrono::seconds(1);
    for (auto& [key, custom] : m_custom) {
        std::error_code ec;
        const auto modified = std::filesystem::last_write_time(custom.file, ec);
        if (!ec && modified != custom.modified) custom.tried[0] = custom.tried[1] = false;
    }
}

GLuint Renderer::Texture(const std::string& path, bool color) {
    if (path.empty()) return 0;
    if (const auto it = m_textures.find(path); it != m_textures.end()) return it->second;
    stbi_set_flip_vertically_on_load(1);
    int w = 0, h = 0, channels = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    GLuint tex = 0;
    if (pixels) {
        glGenTextures(1, &tex);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, color ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glGenerateMipmap(GL_TEXTURE_2D);
        FilterSurfaceTexture(4.0f);
        stbi_image_free(pixels);
    } else {
        Logger::Error("Failed to load VFX texture: " + path);
    }
    m_textures[path] = tex;
    return tex;
}

const Renderer::Mesh& Renderer::GetMesh(const std::string& path, const Simulator& sim, AnimationManager* anim) {
    static const std::string kDefault = "__slash_arc__";
    const std::string& key = path.empty() ? kDefault : path;
    const auto known = m_meshes.find(key);
    if (known != m_meshes.end() && (known->second.vao || key == kDefault)) return known->second;
    if (known != m_meshes.end()) return GetMesh(kDefault, sim, anim);

    const VfxMeshData data = sim.LoadMesh(key, anim);
    Mesh& m = m_meshes[key];
    if (data.IsEmpty()) return GetMesh(kDefault, sim, anim);
    m.indices = static_cast<GLsizei>(data.indices.size());
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.indices.size() * sizeof(uint32_t)), data.indices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.vertices.size() * sizeof(VfxVertex)), data.vertices.data(), GL_STATIC_DRAW);
    const auto attribute = [](GLuint at, GLint size, size_t offset, size_t stride, GLuint divisor) {
        glEnableVertexAttribArray(at);
        glVertexAttribPointer(at, size, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(stride), reinterpret_cast<const void*>(offset));
        glVertexAttribDivisor(at, divisor);
    };
    attribute(0, 3, offsetof(VfxVertex, pos), sizeof(VfxVertex), 0);
    attribute(1, 3, offsetof(VfxVertex, normal), sizeof(VfxVertex), 0);
    attribute(2, 2, offsetof(VfxVertex, uv), sizeof(VfxVertex), 0);
    glBindBuffer(GL_ARRAY_BUFFER, m_instanceVbo);
    for (GLuint i = 0; i < 5; ++i) attribute(3 + i, 4, i * sizeof(glm::vec4), sizeof(Instance), 1);
    return m;
}

// ------------------------------------------------------------------ geometry ---

int Renderer::BuildInstances(const View& v, const Layer& l, const VfxSystemComponent& c) {
    const Pool& p = l.pool;
    const VfxEmitterConfig& e = l.config;
    const int n = p.count;
    if (static_cast<size_t>(n) > m_instances.size()) {
        m_instances.resize(static_cast<size_t>(p.capacity));
        m_sorted.resize(static_cast<size_t>(p.capacity));
        m_order.resize(static_cast<size_t>(p.capacity));
    }
    glm::vec3 tint(1.0f);
    if (VectorParam(c, e.colorParamName, tint)) tint = LinearHdr(tint);
    const Value &sx = l.Property(VfxProperty::ScaleX), &sy = l.Property(VfxProperty::ScaleY), &sz = l.Property(VfxProperty::ScaleZ);
    const Value &opacity = l.Property(VfxProperty::Opacity), &erosion = l.Property(VfxProperty::ErosionThreshold);
    const Value &glow = l.Property(VfxProperty::EmissiveMultiplier), &frame = l.Property(VfxProperty::FlipbookFrame);
    const bool flat = e.rendererType == VfxRendererType::Ring;

    for (int i = 0; i < n; ++i) {
        const float seed = p.lanes[Seed][i], t = std::min(p.lanes[Age][i] * p.lanes[InvLife][i], 1.0f);
        const float size = p.lanes[Size][i] * l.size.At(t) * l.sizeScale;
        const float wide = size * sx.At(t, seed, 0);
        glm::vec4 color = l.color.At(t);
        const float bright = glow.At(t, seed, static_cast<int>(VfxProperty::EmissiveMultiplier));
        Instance& out = m_instances[static_cast<size_t>(i)];
        out.posAge = {p.lanes[PosX][i], p.lanes[PosY][i], p.lanes[PosZ][i], t};
        out.velSeed = {p.lanes[VelX][i], p.lanes[VelY][i], p.lanes[VelZ][i], seed};
        out.rotFrame = {p.lanes[RotX][i], p.lanes[RotY][i], p.lanes[RotZ][i],
                        std::min(p.lanes[Age][i], 1e4f) * e.flipbookFps + frame.At(t, seed, static_cast<int>(VfxProperty::FlipbookFrame))};
        out.color = {color.r * tint.r * bright, color.g * tint.g * bright, color.b * tint.b * bright, color.a * opacity.At(t, seed, static_cast<int>(VfxProperty::Opacity))};
        out.scaleDissolve = {wide, size * sy.At(t, seed, 1), size * (flat ? sx.At(t, seed, 0) : sz.At(t, seed, 2)),
                             (e.dissolveEnabled ? l.dissolve.At(t) : 0.0f) + erosion.At(t, seed, static_cast<int>(VfxProperty::ErosionThreshold))};
    }

    const bool ordered = e.blendMode == VfxBlendMode::Alpha || e.blendMode == VfxBlendMode::Premultiplied;
    if (!e.sortParticles || !ordered || n < 2 || e.depthWrite) return n;
    const glm::vec4 toEye(v.view[0][2], v.view[1][2], v.view[2][2], 0.0f); // Growing towards the camera
    for (int i = 0; i < n; ++i) m_order[static_cast<size_t>(i)] = {glm::dot(m_instances[static_cast<size_t>(i)].posAge, toEye), i};
    std::sort(m_order.begin(), m_order.begin() + n);
    for (int i = 0; i < n; ++i) m_sorted[static_cast<size_t>(i)] = m_instances[static_cast<size_t>(m_order[static_cast<size_t>(i)].second)];
    m_instances.swap(m_sorted);
    return n;
}

void Renderer::Pair(const glm::vec3& pos, const glm::vec3& side, float u, const glm::vec4& color, const glm::vec3& ageDissolveSeed) {
    const float length = glm::length(side);
    const glm::vec3 axis = length > 1e-6f ? side / length : glm::vec3(0, 1, 0);
    m_strip.push_back({pos - side, {u, 0.0f}, color, ageDissolveSeed, axis});
    m_strip.push_back({pos + side, {u, 1.0f}, color, ageDissolveSeed, axis});
}

// All strips of a layer are one draw. Points without any width jump from one to the next.
void Renderer::BreakStrip(const glm::vec3& next) {
    if (m_strip.empty()) return;
    const glm::vec3 last = (m_strip[m_strip.size() - 1].pos + m_strip[m_strip.size() - 2].pos) * 0.5f;
    Pair(last, {}, 0.0f, {}, {});
    Pair(next, {}, 0.0f, {}, {});
}

void Renderer::BuildRibbon(const View& v, const System& s, const Layer& l, const VfxSystemComponent& c) {
    const VfxEmitterConfig& e = l.config;
    glm::vec3 tint(1.0f);
    if (VectorParam(c, e.colorParamName, tint)) tint = LinearHdr(tint);
    const float life = std::max(e.lifetimeMax, 0.05f);
    for (int k = 0; k < kMaxStrands; ++k) {
        const Strand& strand = l.strands[static_cast<size_t>(k)];
        const int stored = strand.count, count = stored + (strand.open && stored > 0 ? 1 : 0); // The last one follows the emitter
        if (count < 2) continue;
        const float seed = (static_cast<float>(k) + 0.5f) / kMaxStrands;
        const auto point = [&](int i) -> const TrailPoint& { return i < stored ? l.Point(k, i) : strand.head; };
        float runStart = 0.0f, runEnd = 1.0f; // Of the connected part being drawn
        const auto emit = [&](const glm::vec3& pos, const glm::vec3& tangent, const glm::vec3& axis, float birth, float dist, bool first) {
            const float t = std::clamp((s.elapsed - birth) / life, 0.0f, 1.0f);
            glm::vec3 side = e.ribbonUseCustomAxis ? axis : glm::cross(tangent, v.eye - pos);
            const float length = glm::length(side);
            side = length > 1e-5f ? side / length : glm::vec3(0, 1, 0);
            glm::vec3 shift(0.0f);
            float width = e.ribbonWidth * 0.5f * l.size.At(t) * l.sizeScale * l.Property(VfxProperty::ScaleX).At(t, seed, 0);
            if (e.ribbonTaper > 0.0f) {
                const float x = std::clamp((dist - runStart) / std::max(runEnd - runStart, 1e-4f), 0.0f, 1.0f);
                const float full = width;
                width *= std::sin(1.5708f * std::min(std::min(x, 1.0f - x) / std::min(e.ribbonTaper, 0.5f), 1.0f));
                if (e.ribbonUseCustomAxis) shift = side * (full - width); // The far edge stays, like the cut of a blade
            }
            glm::vec4 color = l.color.At(t);
            if (e.ribbonUseCustomAxis && e.ribbonTaper <= 0.0f) { // Seen from its side it would end in a hard fold. A blade may
                const glm::vec3 face = glm::cross(tangent, side), toEye = v.eye - pos;
                const float seen = std::abs(glm::dot(face, toEye)) / std::max(glm::length(face) * glm::length(toEye), 1e-6f);
                color.a *= glm::smoothstep(0.04f, 0.55f, seen);
            }
            const float bright = l.Property(VfxProperty::EmissiveMultiplier).At(t, seed, 11);
            color = {color.r * tint.r * bright, color.g * tint.g * bright, color.b * tint.b * bright, color.a * l.Property(VfxProperty::Opacity).At(t, seed, 9)};
            const float gone = (e.dissolveEnabled ? l.dissolve.At(t) : 0.0f) + l.Property(VfxProperty::ErosionThreshold).At(t, seed, 10);
            if (first) BreakStrip(pos);
            Pair(pos + shift, side * std::max(width, 1e-5f), dist * e.ribbonUvTile, color, {t, gone, seed});
        };
        bool first = true;
        for (int i = 0; i + 1 < count; ++i) {
            const TrailPoint &b = point(i), &d = point(i + 1);
            if (d.start) { first = true; continue; }
            const glm::vec3 step = d.pos - b.pos;
            if (glm::dot(step, step) < 1e-10f) continue;
            if (first && e.ribbonTaper > 0.0f) {
                int last = i + 1;
                while (last + 1 < count && !point(last + 1).start) ++last;
                runStart = b.dist;
                runEnd = point(last).dist;
            }
            const glm::vec3 before = i > 0 && !b.start ? point(i - 1).pos : b.pos - step;
            const glm::vec3 after = i + 2 < count && !point(i + 2).start ? point(i + 2).pos : d.pos + step;
            // Catmull-Rom between the points, finer where the trail bends
            const glm::vec3 m0 = (d.pos - before) * 0.5f, m1 = (after - b.pos) * 0.5f;
            const float bend = glm::length(m0 - m1) / std::max(glm::length(step), 1e-5f);
            const int pieces = std::clamp(static_cast<int>(bend * 6.0f) + 1, 1, 6);
            for (int j = first ? 0 : 1; j <= pieces; ++j) {
                const float x = static_cast<float>(j) / static_cast<float>(pieces), x2 = x * x, x3 = x2 * x;
                const glm::vec3 pos = (2 * x3 - 3 * x2 + 1) * b.pos + (x3 - 2 * x2 + x) * m0 + (3 * x2 - 2 * x3) * d.pos + (x3 - x2) * m1;
                const glm::vec3 tangent = (6 * x2 - 6 * x) * (b.pos - d.pos) + (3 * x2 - 4 * x + 1) * m0 + (3 * x2 - 2 * x) * m1;
                emit(pos, tangent, glm::mix(b.axis, d.axis, x), glm::mix(b.birth, d.birth, x), glm::mix(b.dist, d.dist, x), first);
                first = false;
            }
        }
    }
}

void Renderer::AddStrip(const glm::vec3& eye, const glm::vec3* points, int count, float width, float widthEnd, const glm::vec4& color, float age01, float dissolve, float seed, float unit) {
    float along = 0.0f, whole = 0.0f, shown = 0.0f; // Its length, and how much of that is seen from here
    for (int i = 1; i < count; ++i) {
        const glm::vec3 step = points[i] - points[i - 1], toEye = eye - points[i];
        whole += glm::length(step);
        shown += glm::length(glm::cross(step, toEye)) / std::max(glm::length(toEye), 1e-4f);
    }
    // Pointing at the eye, a strip is wider than it is long and would show as loose bars. It fades
    // out then, and wide ones follow the direction of a longer piece, so they do not turn at every bend.
    const float wide = std::max(width, widthEnd), seen = std::clamp(shown / std::max(wide * 1.5f, 1e-4f), 0.0f, 1.0f);
    const int around = std::clamp(static_cast<int>(wide * static_cast<float>(count - 1) / std::max(whole, 1e-4f)), 1, std::max(count / 4, 1));
    const glm::vec4 faded(glm::vec3(color), color.a * seen * seen);
    for (int i = 0; i < count; ++i) {
        const glm::vec3 tangent = points[std::min(i + around, count - 1)] - points[std::max(i - around, 0)];
        glm::vec3 side = glm::cross(tangent, eye - points[i]);
        const float length = glm::length(side), t = static_cast<float>(i) / static_cast<float>(count - 1);
        side = length > 1e-6f ? side / length : glm::vec3(0, 1, 0);
        if (i > 0) along += glm::length(points[i] - points[i - 1]);
        else BreakStrip(points[0]);
        Pair(points[i], side * (glm::mix(width, widthEnd, t) * 0.5f), along / unit, faded, {age01, dissolve, seed});
    }
}

void Renderer::AddBolt(const View& v, const System& s, const Layer& l, float seed, float age01, const glm::vec4& color, float width, float dissolve) {
    const VfxEmitterConfig& e = l.config;
    const uint32_t frame = static_cast<uint32_t>(s.elapsed * std::max(e.beamFlicker, 0.0f));
    const uint32_t shape = static_cast<uint32_t>(seed * 65521.0f) + frame * 7919u;
    glm::vec3 start = l.beamStart, end = l.beamEnd;
    if (e.shape != VfxSpawnShape::Point && e.shapeRadius > 0.0f) // Bolts end at different spots
        end += glm::vec3(Hash(1, shape), Hash(2, shape), Hash(3, shape)) * (e.shapeRadius * 0.7f);
    const glm::vec3 line = end - start;
    const float length = glm::length(line);
    if (length < 1e-3f) return;
    const glm::vec3 forward = line / length, x = glm::normalize(glm::cross(std::abs(forward.y) < 0.95f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0), forward)), y = glm::cross(forward, x);

    constexpr int kMaxPoints = 129;
    glm::vec3 points[kMaxPoints];
    const auto stray = [&](float distance, uint32_t channel) {
        const float at = distance * std::max(e.beamNoiseFrequency, 0.01f);
        const float flowing = Noise(at + s.elapsed * 1.7f, channel + static_cast<uint32_t>(seed * 977.0f), false) * 0.75f + Noise(at * 2.3f - s.elapsed * 2.9f, channel + 50u, false) * 0.35f;
        const float jagged = Noise(at, shape + channel, true) + Noise(at * 2.6f, shape + channel + 11u, true) * 0.5f + Noise(at * 6.8f, shape + channel + 23u, true) * 0.22f;
        return glm::mix(flowing, jagged, std::clamp(e.beamJagged, 0.0f, 1.0f)) * e.beamNoise;
    };
    const int count = std::clamp(e.beamSegments, 2, kMaxPoints - 1) + 1;
    for (int i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1), hold = std::min(1.0f, 6.0f * t * (1.0f - t)); // Both ends stay where they belong
        points[i] = start + line * t + (x * stray(length * t, 101u) + y * stray(length * t, 202u)) * hold + glm::vec3(0, e.beamArc * 4.0f * t * (1.0f - t), 0);
    }
    const float flicker = e.beamFlicker > 0.0f ? 0.78f + 0.22f * Hash(9, shape) : 1.0f;
    glm::vec4 bright = color;
    bright.a *= std::clamp(flicker, 0.0f, 1.0f);
    AddStrip(v.eye, points, count, width, width, bright, age01, dissolve, seed, s.scale);

    for (int b = 0; b < e.beamBranches; ++b) {
        const uint32_t own = shape + 1000u + static_cast<uint32_t>(b) * 131u;
        const float from = 0.12f + 0.7f * (Hash(1, own) * 0.5f + 0.5f);
        const float reach = length * e.beamBranchLength * (0.65f + 0.35f * Hash(2, own));
        const glm::vec3 direction = glm::normalize(forward * 0.9f + x * Hash(3, own) + y * Hash(4, own));
        const int first = std::min(static_cast<int>(from * static_cast<float>(count - 1)), count - 2);
        const glm::vec3 root = points[first];
        glm::vec3 twig[13];
        for (int i = 0; i < 13; ++i) {
            const float t = static_cast<float>(i) / 12.0f;
            twig[i] = root + direction * (reach * t)
                    + (x * Noise(t * 5.0f + 0.01f, own + 5u, true) + y * Noise(t * 5.0f + 0.01f, own + 6u, true)) * (std::min(t * 4.0f, 1.0f) * std::min(e.beamNoise, reach * 0.2f));
        }
        glm::vec4 dim = bright;
        dim.a *= 0.7f;
        AddStrip(v.eye, twig, 13, width * 0.55f, width * 0.04f, dim, age01, dissolve, seed + 0.13f * static_cast<float>(b + 1), s.scale);
    }
}

void Renderer::BuildBeams(const View& v, const System& s, const Layer& l, const VfxSystemComponent& c) {
    const VfxEmitterConfig& e = l.config;
    glm::vec3 tint(1.0f);
    if (VectorParam(c, e.colorParamName, tint)) tint = LinearHdr(tint);
    const auto bolt = [&](float t, float seed, float size) {
        glm::vec4 color = l.color.At(t);
        const float bright = l.Property(VfxProperty::EmissiveMultiplier).At(t, seed, 11);
        color = {color.r * tint.r * bright, color.g * tint.g * bright, color.b * tint.b * bright, color.a * l.Property(VfxProperty::Opacity).At(t, seed, 9)};
        AddBolt(v, s, l, seed, t, color, e.ribbonWidth * size * l.size.At(t) * l.sizeScale * l.Property(VfxProperty::ScaleX).At(t, seed, 0),
                (e.dissolveEnabled ? l.dissolve.At(t) : 0.0f) + l.Property(VfxProperty::ErosionThreshold).At(t, seed, 10));
    };
    if (e.beamContinuous && l.active) { // Its life starts again every lifetimeMax seconds
        const float life = std::max(e.lifetimeMax, 0.05f);
        for (int k = 0; k < std::clamp(e.strands, 1, kMaxStrands); ++k) bolt(std::fmod(l.age, life) / life, (static_cast<float>(k) + 0.37f) / kMaxStrands, 1.0f);
    }
    for (int i = 0; i < l.pool.count; ++i)
        bolt(std::min(l.pool.lanes[Age][i] * l.pool.lanes[InvLife][i], 1.0f), l.pool.lanes[Seed][i], l.pool.lanes[Size][i]);
}

// ------------------------------------------------------------------- drawing ---

void Renderer::CopyScene(const View& v) {
    glActiveTexture(GL_TEXTURE0 + kScene);
    if (v.sceneTex) { glBindTexture(GL_TEXTURE_2D, v.sceneTex); return; }
    if (!m_sceneCopy) glGenTextures(1, &m_sceneCopy);
    glBindTexture(GL_TEXTURE_2D, m_sceneCopy);
    if (m_sceneW != v.width || m_sceneH != v.height) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, v.width, v.height, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        m_sceneW = v.width;
        m_sceneH = v.height;
        m_sceneDirty = true;
    }
    if (!m_sceneDirty || m_sceneCopies >= 3) return;
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, v.width, v.height);
    m_sceneDirty = false;
    ++m_sceneCopies;
}

// Previews and tests draw particles without the SceneRenderer that fills these
void Renderer::BindFallbacks(const View& v) {
    const LightingComponent& lighting = v.world.GetLightingSettings();
    GLint bound = 0;
    glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, shaderlib::kLightingBlock, &bound);
    if (!bound) {
        shaderlib::FrameData frame;
        frame.cascades = 0.0f;
        shaderlib::UploadLighting(lighting, frame);
    }
    glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, shaderlib::kLightsBlock, &bound);
    if (!bound) shaderlib::UploadLights(nullptr, 0, nullptr, 0);

    glActiveTexture(GL_TEXTURE0 + shaderlib::kEnvironment);
    glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &bound);
    if (bound) return;
    if (!m_fallbackCube) { // A plain sky: bright above, a horizon, dark ground
        const glm::vec3 zenith = shaderlib::Lin(lighting.skyZenithColor), horizon = shaderlib::Lin(lighting.skyHorizonColor), ground(0.10f, 0.11f, 0.10f);
        glGenTextures(1, &m_fallbackCube);
        glBindTexture(GL_TEXTURE_CUBE_MAP, m_fallbackCube);
        constexpr int kSize = 32;
        std::vector<glm::vec3> pixels(kSize * kSize);
        for (int face = 0; face < 6; ++face) {
            for (int y = 0; y < kSize; ++y) for (int x = 0; x < kSize; ++x) {
                const float a = (static_cast<float>(x) + 0.5f) / kSize * 2.0f - 1.0f, b = (static_cast<float>(y) + 0.5f) / kSize * 2.0f - 1.0f;
                const glm::vec3 dir = glm::normalize(face == 2 ? glm::vec3(a, 1, b) : face == 3 ? glm::vec3(a, -1, -b) : glm::vec3(a, -b, 1));
                pixels[static_cast<size_t>(y * kSize + x)] = dir.y > 0.0f ? glm::mix(horizon, zenith, glm::smoothstep(0.0f, 0.7f, dir.y)) : glm::mix(horizon, ground, glm::smoothstep(0.0f, 0.12f, -dir.y));
            }
            glTexImage2D(static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), 0, GL_RGB16F, kSize, kSize, 0, GL_RGB, GL_FLOAT, pixels.data());
        }
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    glBindTexture(GL_TEXTURE_CUBE_MAP, m_fallbackCube);
}

void Renderer::SetMaterial(const Shader& p, const View& v, const System& s, const Layer& l, const VfxSystemComponent& c) {
    const VfxEmitterConfig& e = l.config;
    const GLuint textures[] = {Texture(e.texturePath, true), 0, Texture(e.noiseTexPath, false), Texture(e.distortionTexPath, false), Texture(e.rampTexPath, true)};
    for (int i = 0; i < 5; ++i) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + i));
        glBindTexture(GL_TEXTURE_2D, i == kDepth ? (v.depthTex ? v.depthTex : m_white) : textures[i] ? textures[i] : m_white);
    }
    const bool lit = e.litParticles;
    const bool soft = e.rendererType == VfxRendererType::Sprite ? e.facing == VfxFacing::Camera : e.rendererType == VfxRendererType::Ring && e.ringHeight != 0.0f;
    const Value& erosion = l.Property(VfxProperty::ErosionThreshold);
    const bool shines = e.blendMode != VfxBlendMode::Multiply && e.blendMode != VfxBlendMode::Distortion;
    const float brightness = shines ? BrightnessOf(c) : 1.0f;
    const float glow = e.blendMode == VfxBlendMode::Multiply ? 1.0f : FloatParam(c, e.emissiveParamName, e.emissiveBoost) * brightness;
    const bool tinted = shines && s.tint.strength > 0.0f;
    const glm::vec2 inverse(1.0f / static_cast<float>(std::max(1, v.width)), 1.0f / static_cast<float>(std::max(1, v.height)));

    p.Set("uInvViewport", inverse);
    p.Set("uSoftFade", soft && v.depthTex ? e.softFadeDistance : 0.0f);
    p.Set("uUvScroll", e.uvScroll);
    p.Set("uRendererMode", static_cast<int>(e.rendererType));
    p.Set("uProceduralShape", e.proceduralShape);
    p.Set("uDissolveEnabled", e.dissolveEnabled || !erosion.IsConstant() || erosion.a > 0.0f);
    p.Set("uDissolveEdgeWidth", e.dissolveEdgeWidth);
    p.Set("uDissolveEdgeColor", tinted ? Retint(LinearHdr(e.dissolveEdgeColor), s.tint) : LinearHdr(e.dissolveEdgeColor));
    p.Set("uTint", tinted ? glm::vec4(s.tint.color, s.tint.strength) : glm::vec4(0.0f));
    p.Set("uTintLeast", s.tint.least);
    if (const GLint at = p.Location("uHasTex"); at >= 0) glUniform4i(at, textures[0] != 0, textures[2] != 0, textures[3] != 0, textures[4] != 0);
    p.Set("uDepthShape", glm::vec2(v.projection[2][2], v.projection[3][2]));
    p.Set("uUvTile", e.uvTile);
    p.Set("uPolar", e.polarUv);
    p.Set("uNoiseShape", glm::vec3(e.noiseScroll, e.noiseScale));
    p.Set("uVfxTime", s.elapsed);
    p.Set("uDistortion", e.distortionStrength);
    p.Set("uBlend", static_cast<int>(e.blendMode));
    const bool closed = e.meshPath == "__shard__" || e.meshPath == "__sphere__" || e.meshPath == "__cube__" || e.meshPath == "__cylinder__";
    p.Set("uCullBack", e.rendererType == VfxRendererType::Mesh && e.blendMode == VfxBlendMode::Alpha && closed ? 1.0f : 0.0f);
    p.Set("uMaterial", glm::vec4(e.roughness, e.metallic, e.litStyle == VfxLitStyle::Iridescent ? std::max(e.iridescence, 0.6f) : e.iridescence, glow));
    if (lit) {
        const bool puff = e.rendererType == VfxRendererType::Sprite && e.roughness >= 0.6f && e.metallic < 0.5f;
        p.Set("uLit", glm::vec2(puff ? 1.0f : 0.0f, e.litStyle == VfxLitStyle::Scene ? -1.0f : e.litStyle == VfxLitStyle::Cel ? 1.0f : 0.0f));
        p.Set("uLitBrightness", std::sqrt(brightness)); // Of the light that falls on it
    }
    if (e.customFragPath.empty()) return;

    // Names from before, for custom shaders
    p.Set("uHasTexture", textures[0] != 0);
    const float a = v.projection[2][2], b = v.projection[3][2];
    p.Set("uNearFar", glm::vec2(b / (a - 1.0f), b / (a + 1.0f)));
    p.Set("uTime", s.elapsed);
    p.Set("uEmissiveBoost", glow);
    p.Set("uPremultiplied", e.blendMode == VfxBlendMode::Premultiplied);
    char name[128];
    for (const auto& [param, value] : c.params) {
        const int length = std::snprintf(name, sizeof(name), "uParam_%s", param.c_str());
        if (length <= 0 || length >= static_cast<int>(sizeof(name))) continue;
        const std::string_view key(name, static_cast<size_t>(length));
        if (value.type == VfxParamType::Float) p.Set(key, value.f);
        else p.Set(key, value.v);
    }
}

void Renderer::DrawLayer(const View& v, const System& s, const Layer& l, const VfxSystemComponent& c, const Simulator& sim, AnimationManager* anim) {
    const VfxEmitterConfig& e = l.config;
    const bool strip = e.rendererType == VfxRendererType::Ribbon || e.rendererType == VfxRendererType::Beam;
    int instances = 1;
    if (strip) {
        m_strip.clear();
        if (e.rendererType == VfxRendererType::Ribbon) BuildRibbon(v, s, l, c);
        else BuildBeams(v, s, l, c);
        if (m_strip.size() < 4) return;
    } else {
        instances = BuildInstances(v, l, c);
        if (instances == 0) return;
    }
    const Shader* p = Program(e, strip);
    if (!p) return;
    if (e.blendMode == VfxBlendMode::Distortion) CopyScene(v);
    p->Use();
    p->Set("uVfxViewProj", v.projection * v.view);
    p->Set("uVfxEye", v.eye);
    SetMaterial(*p, v, s, l, c);
    SetBlend(e.blendMode);
    glDepthMask(e.depthWrite ? GL_TRUE : GL_FALSE);

    if (strip) {
        const int quads = static_cast<int>(m_strip.size() / 2) - 1;
        glBindVertexArray(m_stripVao);
        if (quads > m_stripQuads) {
            m_stripQuads = std::max(quads, 2048);
            m_stripQuads = std::max(m_stripQuads, static_cast<int>(m_strip.capacity() / 2));
            std::vector<uint32_t> indices;
            indices.reserve(static_cast<size_t>(m_stripQuads) * 6);
            for (uint32_t i = 0; i < static_cast<uint32_t>(m_stripQuads) * 2; i += 2) indices.insert(indices.end(), {i, i + 1, i + 3, i, i + 3, i + 2});
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)), indices.data(), GL_STATIC_DRAW);
        }
        const GLsizeiptr bytes = static_cast<GLsizeiptr>(m_strip.size() * sizeof(StripVertex));
        glBindBuffer(GL_ARRAY_BUFFER, m_stripVbo);
        glBufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_STREAM_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, m_strip.data());
        glDrawElementsInstanced(GL_TRIANGLES, quads * 6, GL_UNSIGNED_INT, nullptr, 1);
        FrameStats().Draw(quads * 2);
    } else {
        static const std::string kQuad = "__quad__", kRing = "__ring__";
        const bool sprite = e.rendererType == VfxRendererType::Sprite, ring = e.rendererType == VfxRendererType::Ring;
        const Mesh& mesh = GetMesh(sprite ? kQuad : ring ? kRing : e.meshPath, sim, anim);
        if (!mesh.vao) return;
        p->Set("uVfxRight", glm::vec3(v.view[0][0], v.view[1][0], v.view[2][0]));
        p->Set("uVfxUp", glm::vec3(v.view[0][1], v.view[1][1], v.view[2][1]));
        p->Set("uVfxKind", ring ? 5 : !sprite ? (e.velocityAligned ? 4 : 3) : e.velocityAligned ? 1 : e.facing == VfxFacing::Fixed ? 2 : 0);
        bool aligned = e.alignToNormal;
        for (const VfxForce& f : e.forces) aligned |= f.type == VfxForceType::Collision && f.enabled && f.alignToNormal;
        p->Set("uVfxAligned", aligned);
        p->Set("uVfxStretch", e.stretchFactor);
        p->Set("uVfxRing", glm::vec2(e.ringHeight == 0.0f ? std::clamp(e.ringInnerRatio, 0.05f, 0.96f) : e.ringInnerRatio, e.ringHeight));
        if (const GLint at = p->Location("uVfxFlipbook"); at >= 0) glUniform2i(at, std::max(1, e.flipbookCols), std::max(1, e.flipbookRows));
        p->Set("uVfxFlipBlend", e.flipbookBlend);
        const GLsizeiptr bytes = static_cast<GLsizeiptr>(static_cast<size_t>(instances) * sizeof(Instance));
        glBindBuffer(GL_ARRAY_BUFFER, m_instanceVbo);
        glBufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_STREAM_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, m_instances.data());
        glBindVertexArray(mesh.vao);
        glDrawElementsInstanced(GL_TRIANGLES, mesh.indices, GL_UNSIGNED_INT, nullptr, instances);
        FrameStats().Draw(mesh.indices / 3, instances);
    }
    FrameStats().activeParticles += l.pool.count;
    if (e.blendMode != VfxBlendMode::Distortion) m_sceneDirty = true;
}

void Renderer::Prepare(const VfxSystemComponent& c) {
    for (const VfxEmitterConfig& e : c.emitters) {
        if (!e.enabled) continue;
        Program(e, e.rendererType == VfxRendererType::Ribbon || e.rendererType == VfxRendererType::Beam);
        Texture(e.texturePath, true);
        Texture(e.noiseTexPath, false);
        Texture(e.distortionTexPath, false);
        Texture(e.rampTexPath, true);
    }
}

void Renderer::Draw(const View& v, std::vector<Item>& items, const Simulator& sim, AnimationManager* anim) {
    WatchCustomShaders();
    const Frustum frustum = Frustum::FromMatrix(v.projection * v.view);
    m_items.clear();
    for (const Item& item : items) {
        if (!item.system->hasBounds) continue;
        if (!frustum.BoxVisible(item.system->low, item.system->high)) { ++FrameStats().culledObjects; continue; }
        const glm::vec3 away = (item.system->low + item.system->high) * 0.5f - v.eye;
        m_items.emplace_back(-glm::dot(away, away), item);
    }
    if (m_items.empty()) return;
    std::sort(m_items.begin(), m_items.end(), [](const auto& a, const auto& b) { return a.first < b.first; }); // Far ones first

    const GlState saved;
    if (saved.DrawFbo() != 0) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE); // Clicks go through particles
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(saved.DrawFbo()));
    BindFallbacks(v);
    shaderlib::CameraData camera{v.projection * v.view, v.view, v.projection, glm::inverse(v.projection * v.view), v.eye, v.seconds,
                                 {static_cast<float>(v.width), static_cast<float>(v.height)}, 0.0f, 0.0f};
    camera.nearPlane = v.projection[3][2] / (v.projection[2][2] - 1.0f);
    camera.farPlane = v.projection[3][2] / (v.projection[2][2] + 1.0f);
    camera.lastViewProj = camera.viewProj;
    shaderlib::UploadCamera(camera);

    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    m_sceneDirty = true;
    m_sceneCopies = 0;
    for (const auto& [distance, item] : m_items) {
        ++FrameStats().visibleObjects;
        for (const auto& l : item.system->layers)
            if (l->config.enabled && l->hasBounds && frustum.BoxVisible(l->low, l->high)) DrawLayer(v, *item.system, *l, *item.component, sim, anim);
    }
}

} // namespace velvet::vfx
