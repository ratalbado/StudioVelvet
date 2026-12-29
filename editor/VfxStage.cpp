#include "editor/VfxStage.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/project/Project.hpp"
#include "engine/render/ShaderLib.hpp"
#include "engine/scene/SceneSerializer.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace velvet {

namespace {

constexpr const char* kFloorVert = R"GLSL(#version 330 core
out vec2 vNdc;
void main() {
    vNdc = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0;
    gl_Position = vec4(vNdc, 1.0, 1.0);
}
)GLSL";
constexpr const char* kFloorFrag = R"GLSL(#version 330 core
in vec2 vNdc;
layout (location = 0) out vec4 FragColor;
uniform mat4 uViewProj, uInverse;
uniform vec3 uEye, uTop, uBottom;
uniform int uFloor;
float Lines(vec2 p, float cell, float width) {
    vec2 q = p / cell, w = max(fwidth(q), vec2(1e-5));
    vec2 d = abs(fract(q - 0.5) - 0.5) / w;
    return (1.0 - clamp(min(d.x, d.y) / width, 0.0, 1.0)) * clamp(1.4 - max(w.x, w.y) * 2.5, 0.0, 1.0);
}
void main() {
    vec4 a = uInverse * vec4(vNdc, -1.0, 1.0), b = uInverse * vec4(vNdc, 1.0, 1.0);
    vec3 dir = normalize(b.xyz / b.w - a.xyz / a.w);
    vec3 color = mix(uBottom, uTop, smoothstep(-0.12, 0.55, dir.y));
    float depth = 1.0, t = -uEye.y / (abs(dir.y) < 1e-4 ? 1e-4 : dir.y);
    vec3 p = uEye + dir * t;
    float line = max(Lines(p.xz, 1.0, 1.2) * 0.30, Lines(p.xz, 5.0, 1.5) * 0.65);
    if (uFloor != 0 && t > 0.0) {
        float r = length(p.xz), fade = exp(-0.045 * r);
        vec3 ground = uBottom * 0.72 + (uTop * 0.5 + 0.035) * line;
        if (uFloor == 2) { // A pool of light, with lines so faint that they only show how big things are
            fade = smoothstep(46.0, 6.0, r);
            ground = uBottom * mix(0.50, 1.55, exp(-r * r * 0.022)) * (1.0 + line * 0.22);
        }
        color = mix(color, ground, fade);
        vec4 clip = uViewProj * vec4(p, 1.0);
        if (fade > 0.02) depth = clamp(clip.z / clip.w * 0.5 + 0.5, 0.0, 1.0);
    }
    if (uFloor == 2) color *= 1.0 - 0.16 * dot(vNdc, vNdc);
    FragColor = vec4(color, 1.0);
    gl_FragDepth = depth;
}
)GLSL";

} // namespace

glm::vec3 VfxCamera::Eye() const {
    return center + glm::vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)) * distance;
}

// ----------------------------------------------------------------- framing ---

void VfxFraming::Add(const glm::vec3& low, const glm::vec3& high) {
    m_low = glm::min(m_low, low);
    m_high = glm::max(m_high, high);
    m_usualLow += low;
    m_usualHigh += high;
    ++m_seen;
}

VfxCamera VfxFraming::Camera(float aspect, float height, float most) const {
    glm::vec3 low(-1.0f, height, -1.0f), high(1.0f, height + 2.0f, 1.0f);
    if (m_seen) { // A few sparks that fly far do not make everything else tiny
        low = glm::mix(m_usualLow / static_cast<float>(m_seen), m_low, 0.45f);
        high = glm::mix(m_usualHigh / static_cast<float>(m_seen), m_high, 0.45f);
    }
    low.y = std::max(low.y, 0.0f);
    high.y = std::max(high.y, low.y + 0.2f);
    const glm::vec3 half = glm::min((high - low) * 0.5f, glm::vec3(0.5f, 0.42f, 0.5f) * most);
    VfxCamera camera;
    camera.center = (low + high) * 0.5f;
    if (most < 1e8f) camera.center = {0.0f, low.y + half.y, 0.0f};
    if (half.z > half.x * 1.6f) camera.yaw = 1.15f; // A fireball flies past, not at you

    // Near enough that the corners of the box touch the edge of the picture
    const float up = std::tan(glm::radians(22.5f)), side = up * aspect;
    const glm::mat3 turned(glm::lookAt(camera.Eye(), camera.center, glm::vec3(0, 1, 0)));
    float distance = 1.5f;
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 p = turned * (half * glm::vec3(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f));
        distance = std::max({distance, p.z + std::abs(p.x) / side, p.z + std::abs(p.y) / up});
    }
    camera.distance = std::min(distance, 60.0f);
    return AboveFloor(camera);
}

VfxCamera AboveFloor(VfxCamera camera) {
    camera.center.y = std::max(camera.center.y, 0.3f - camera.distance * std::sin(camera.pitch));
    return camera;
}

bool VfxSnaps::HaveArrived() {
    if (!m_buffer) return true;
    if (!m_sent) m_sent = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    const GLenum state = glClientWaitSync(m_sent, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
    return state != GL_TIMEOUT_EXPIRED;
}

std::vector<VfxSight> VfxSnaps::Compare() {
    std::vector<VfxSight> sights;
    const size_t count = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_buffer);
    if (const auto* pixels = m_buffer ? static_cast<const unsigned char*>(glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, static_cast<GLsizeiptr>(count * 3) * (m_count + 1), GL_MAP_READ_BIT)) : nullptr) {
        for (int n = 1; n <= m_count; ++n) {
            VfxSight& sight = sights.emplace_back();
            sight.width = m_width;
            sight.height = m_height;
            sight.covered.resize(count);
            const unsigned char* with = pixels + count * 3 * static_cast<size_t>(n);
            for (size_t i = 0; i < count; ++i) {
                int most = 0;
                for (size_t k = i * 3; k < i * 3 + 3; ++k) most = std::max(most, std::abs(static_cast<int>(with[k]) - static_cast<int>(pixels[k])));
                const float c = static_cast<float>(most) / 255.0f;
                sight.covered[i] = c;
                sight.light += c * c; // Fire counts more than the smoke after it
            }
        }
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    sights.resize(static_cast<size_t>(m_count));
    Clear();
    return sights;
}

void VfxSnaps::Clear() {
    if (m_buffer) glDeleteBuffers(1, &m_buffer);
    if (m_sent) glDeleteSync(m_sent);
    *this = {};
}

void VfxSight::Add(const VfxSight& other) {
    if (covered.size() != other.covered.size()) { *this = other; return; }
    for (size_t i = 0; i < covered.size(); ++i) covered[i] = std::max(covered[i], other.covered[i]);
    light = std::max(light, other.light);
}

VfxCamera VfxSight::Closer(VfxCamera camera, float fill, float cut) const {
    if (covered.empty() || light <= 0.0f) return camera;
    const auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= width || y >= height ? 0.0f : covered[static_cast<size_t>(y * width + x)]; };
    std::vector<float> columns(static_cast<size_t>(width)), rows(static_cast<size_t>(height));
    for (const int neighbors : {3, 0}) { // A lonely spark does not count, unless there is nothing else
        float total = 0.0f;
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            const float c = at(x, y);
            if (c < 0.035f) continue;
            int near = 0;
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) near += (dx || dy) && at(x + dx, y + dy) >= 0.035f;
            if (near < neighbors) continue;
            columns[static_cast<size_t>(x)] += c;
            rows[static_cast<size_t>(y)] += c;
            total += c;
        }
        if (total > 2.0f) break;
    }
    // From -1 to 1, without the last bit at each end
    const auto range = [&](const std::vector<float>& sums) {
        float total = 0.0f;
        for (const float s : sums) total += s;
        const int count = static_cast<int>(sums.size());
        const auto edge = [&](bool last) {
            const float wanted = total * cut;
            float sum = 0.0f;
            for (int n = 0; n < count; ++n) {
                const float here = sums[static_cast<size_t>(last ? count - 1 - n : n)];
                if (here > 0.0f && sum + here >= wanted) {
                    const float in = (static_cast<float>(n) + (wanted - sum) / here) / static_cast<float>(count) * 2.0f - 1.0f;
                    return last ? -in : in;
                }
                sum += here;
            }
            return last ? 1.0f : -1.0f;
        };
        return glm::vec2(edge(false), edge(true));
    };
    const glm::vec2 x = range(columns), y = range(rows);
    const float up = std::tan(glm::radians(22.5f)) * camera.distance, side = up * static_cast<float>(width) / static_cast<float>(height);
    const glm::mat3 turned = glm::transpose(glm::mat3(glm::lookAt(camera.Eye(), camera.center, glm::vec3(0, 1, 0))));
    camera.center += turned * glm::vec3((x.x + x.y) * 0.5f * side, (y.x + y.y) * 0.5f * up, 0.0f);
    camera.distance = std::clamp(camera.distance * std::max(x.y - x.x, y.y - y.x) * 0.5f / fill, 1.2f, 60.0f);
    return AboveFloor(camera);
}

// ------------------------------------------------------------------- looks ---

VfxBackdrop BackdropFor(const VfxSystemComponent& effect) {
    int glowing = 0, solid = 0, clear = 0;
    bool colorful = false; // Soap bubbles
    for (const VfxEmitterConfig& e : effect.emitters) {
        if (e.blendMode == VfxBlendMode::Distortion) continue;
        if (e.velocityAligned || (e.litParticles && e.proceduralShape == 5 && e.rendererType == VfxRendererType::Sprite)) { // Raindrops and bubbles
            ++clear;
            colorful |= e.litParticles && e.iridescence > 0.5f;
            continue;
        }
        const bool glows = e.blendMode == VfxBlendMode::Additive || e.blendMode == VfxBlendMode::SoftAdditive || (!e.litParticles && e.emissiveBoost > 1.5f);
        ++(glows ? glowing : solid);
    }
    if (colorful) return {{0.018f, 0.020f, 0.052f}, {0.040f, 0.043f, 0.095f}, VfxFloor::Soft, false};
    if (clear > 0 && clear + 1 >= solid && glowing <= clear) return {{0.010f, 0.030f, 0.062f}, {0.022f, 0.070f, 0.120f}, VfxFloor::Soft, false}; // One sees them best before something dark
    if (solid > glowing) return {{0.035f, 0.150f, 0.380f}, {0.120f, 0.330f, 0.560f}, VfxFloor::Soft, false};
    return {{0.022f, 0.025f, 0.062f}, {0.048f, 0.051f, 0.112f}};
}

LightingComponent StageLight(const VfxBackdrop& backdrop) {
    LightingComponent light = BuiltinLighting(7); // New projects start with it, so colors and glow look like in the game
    light.autoExposure = 0.0f; // Or brighter effects would look the same
    light.sunDirection = glm::normalize(glm::vec3(-0.15f, 0.85f, 0.55f)); // Over the shoulder of the camera
    light.skyAmbientColor = {0.78f, 0.84f, 0.95f};
    light.groundBounceColor = {0.42f, 0.44f, 0.50f}; // Gray smoke stays gray
    if (backdrop.night) { // Smoke does not outshine the fire
        light.sunIntensity = 0.45f;
        light.skyAmbientColor = {0.40f, 0.43f, 0.56f};
        light.groundBounceColor = {0.26f, 0.27f, 0.34f};
        light.ambientColor = {0.16f, 0.17f, 0.22f};
    }
    return light;
}

float RoomAround(const VfxSystemComponent& effect) {
    float small = 1e9f;
    for (const VfxEmitterConfig& e : effect.emitters)
        if (e.enabled && e.spawnRate > 0.0f && e.shape == VfxSpawnShape::Box && std::min(e.shapeBoxExtents.x, e.shapeBoxExtents.z) >= 4.0f) small = std::min(small, e.sizeMax);
    return small > 1e8f ? 0.0f : 6.0f * (1.0f + 0.35f * std::max(small - 1.0f, 0.0f)) * std::max(effect.sizeScale, 1.0f);
}

std::string EffectName(const std::string& presetPath) {
    const VfxBuiltinPreset* builtin = FindVfxBuiltinPreset(presetPath);
    if (!builtin) return presetPath.empty() ? std::string() : AssetDisplayName(presetPath);
    std::string name = builtin->title;
    std::erase(name, ' ');
    return name;
}

float StandingHeight(const VfxSystemComponent& c) {
    if (c.placeHeight > 0.0f) return c.placeHeight * c.sizeScale;
    const VfxBuiltinPreset* builtin = FindVfxBuiltinPreset(EffectName(c.presetPath));
    return builtin ? builtin->height * c.sizeScale : 0.0f;
}

float LongestLife(const VfxEmitterConfig& e) { return std::max(e.lifetimeMin, e.lifetimeMax); }

bool KeepsSpawning(const VfxEmitterConfig& e) {
    return e.spawnRate > 0.0f || e.spawnPerMeter > 0.0f || e.rendererType == VfxRendererType::Ribbon || (e.rendererType == VfxRendererType::Beam && e.beamContinuous) ||
           std::any_of(e.bursts.begin(), e.bursts.end(), [](const VfxBurst& b) { return b.cycles <= 0; });
}

float FillSeconds(const VfxSystemComponent& c) {
    if (!c.looping) return 0.0f;
    float life = 0.0f;
    for (const VfxEmitterConfig& e : c.emitters) if (e.enabled) life = std::max(life, LongestLife(e));
    return std::clamp(life - c.prewarm, 0.0f, 8.0f);
}

float VisibleSeconds(const VfxSystemComponent& c) {
    const auto spawnsUntil = [&](const VfxEmitterConfig& e) { // -1 = only another layer spawns it
        const float end = e.emitTime > 0.0f ? std::min(e.startDelay + e.emitTime, c.duration) : c.duration;
        if (KeepsSpawning(e)) return end;
        float last = -1.0f;
        for (const VfxBurst& b : e.bursts) last = std::max(last, e.startDelay + b.time + static_cast<float>(std::max(b.cycles, 1) - 1) * b.interval);
        return std::min(last, end);
    };
    float seconds = 0.1f;
    for (const VfxEmitterConfig& e : c.emitters) {
        if (!e.enabled) continue;
        const float until = spawnsUntil(e);
        if (until < 0.0f) continue;
        const float gone = until + (e.rendererType == VfxRendererType::Beam && e.beamContinuous ? 0.0f : LongestLife(e));
        seconds = std::max(seconds, gone);
        for (const VfxSubEmitter& sub : e.subEmitters)
            for (const VfxEmitterConfig& other : c.emitters) if (other.enabled && other.name == sub.target) seconds = std::max(seconds, gone + LongestLife(other));
    }
    return seconds;
}

// ------------------------------------------------------------------ drawing ---

void VfxStage::Snap(VfxSnaps& snaps, VfxManager& vfx, World& world, const VfxCamera& camera, float aspect, const VfxBackdrop& backdrop, const GraphicsSettings& graphics, float time) {
    if (snaps.m_count >= VfxSnaps::kMost) return;
    const bool first = !snaps.m_buffer;
    if (first) {
        snaps.m_width = 80;
        snaps.m_height = std::clamp(static_cast<int>(std::lround(80.0f / std::max(aspect, 0.1f))), 24, 160);
        glGenBuffers(1, &snaps.m_buffer);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, snaps.m_buffer);
        glBufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(snaps.m_width) * snaps.m_height * 3 * (VfxSnaps::kMost + 1), nullptr, GL_STREAM_READ);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    const auto take = [&](VfxManager* effects, int place) {
        Render(effects, world, m_small, snaps.m_width, snaps.m_height, camera, backdrop, StageLight(backdrop), graphics, time);
        m_small.BindDisplayTarget();
        glBindBuffer(GL_PIXEL_PACK_BUFFER, snaps.m_buffer);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, snaps.m_width, snaps.m_height, GL_RGB, GL_UNSIGNED_BYTE, reinterpret_cast<void*>(static_cast<intptr_t>(snaps.m_width) * snaps.m_height * 3 * place));
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        m_small.Unbind();
    };
    if (first) take(nullptr, 0);
    take(&vfx, ++snaps.m_count);
}

void VfxStage::Render(VfxManager* vfx, World& world, Framebuffer& target, int width, int height, const VfxCamera& camera, const VfxBackdrop& backdrop,
                      LightingComponent light, const GraphicsSettings& graphics, float time, float mostPixels) {
    if (!m_floor && !m_floor.Compile(kFloorVert, kFloorFrag, "VFX preview")) return;
    if (!m_vao) glGenVertexArrays(1, &m_vao);
    target.Resize(width, height, std::min(1.0f, std::sqrt(mostPixels / (static_cast<float>(width) * static_cast<float>(height)))));
    light.fogEnabled = light.heightFogEnabled = light.godRaysEnabled = light.lensFlareEnabled = light.underwater = light.causticsEnabled = false;
    light.underwaterWaveIntensity = light.vignetteIntensity = light.chromaticAberration = 0.0f;

    const glm::vec3 eye = camera.Eye();
    const glm::mat4 view = glm::lookAt(eye, camera.center, glm::vec3(0, 1, 0));
    const glm::mat4 projection = glm::perspective(glm::radians(45.0f), static_cast<float>(width) / static_cast<float>(height), 0.05f, 400.0f);
    const glm::mat4 viewProj = projection * view;

    target.Bind();
    target.Clear(backdrop.bottom);
    glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_ALWAYS);
    m_floor.Use();
    m_floor.Set("uViewProj", viewProj);
    m_floor.Set("uInverse", glm::inverse(viewProj));
    m_floor.Set("uEye", eye);
    m_floor.Set("uTop", backdrop.top);
    m_floor.Set("uBottom", backdrop.bottom);
    m_floor.Set("uFloor", static_cast<int>(backdrop.floor));
    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDepthFunc(GL_LESS);
    glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    target.CopyDepthForSoftParticles();
    target.Bind();

    shaderlib::FrameData frame; // SceneRenderer fills it again for the 3D view
    frame.cascades = 0.0f;
    shaderlib::UploadLighting(light, frame);
    world.Registry().get<LightingComponent>(world.GetLighting()) = light;
    if (vfx) vfx->Render(world, view, projection, eye, target.GetDepthCopyTexture(), target.Width(), target.Height(), time);
    target.Unbind();
    target.ResolvePostProcess(light, graphics, viewProj, time);
}

void VfxStage::Destroy() {
    m_floor.Destroy();
    m_small.Destroy();
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    m_vao = 0;
}

} // namespace velvet
