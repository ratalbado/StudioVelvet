#include "engine/render/Vegetation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>

#include "engine/render/RenderStats.hpp"
#include "engine/render/ShaderLib.hpp"

namespace velvet {

namespace {

#include "engine/render/Vegetation.inl"

// Rings around the camera: where each ends (part of the whole distance), blades per square meter,
// points per blade (pairs and a tip), width of a blade in meters
struct Ring { float end; int blades, corners; float width; };
constexpr Ring kHigh[3] = {{0.22f, 680, 7, 0.0085f}, {0.50f, 320, 5, 0.013f}, {1.0f, 120, 3, 0.025f}};
constexpr Ring kMedium[3] = {{0.25f, 480, 5, 0.0105f}, {0.55f, 240, 5, 0.015f}, {1.0f, 100, 3, 0.028f}};
const Ring* Rings(int quality) { return quality >= 3 ? kHigh : kMedium; }

long long Square(int x, int z) { return static_cast<long long>(x) << 32 | static_cast<unsigned>(z); }

constexpr int kMostLeaves = 26000;

// Points of neighboring triangles are shared, so each is worked out only once
void FillIndices(GLuint buffer, const std::vector<uint32_t>& one, int points, int copies) {
    std::vector<uint32_t> all;
    all.reserve(one.size() * static_cast<size_t>(copies));
    for (int i = 0; i < copies; ++i) for (const uint32_t v : one) all.push_back(v + static_cast<uint32_t>(i * points));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(all.size() * sizeof(uint32_t)), all.data(), GL_STATIC_DRAW);
}

} // namespace

bool Vegetation::Init() {
    const std::string head = "#version 330 core\n" + shaderlib::Blocks(), lit = head + shaderlib::Surface(), corner = head + shaderlib::SurfaceInVertexShader();
    m_grass.Start(corner + kPlantRandom + kGrassVert, lit + kGrassFrag, "Grass", shaderlib::Attach);
    m_leaf.Start(corner + kPlantRandom + kLeafVert, lit + kLeafFrag, "Leaves", shaderlib::Attach);
    m_leafDepth.Start("#version 330 core\n#define SHADOW\n" + shaderlib::Blocks() + kPlantRandom + kLeafVert, "#version 330 core\nvoid main() {}\n", "LeafShadows", shaderlib::Attach);
    glGenVertexArrays(2, m_leafVao);
    glGenBuffers(2, m_leafIndices);
    for (int i = 0; i < 2; ++i) {
        const int half = i == 0 ? 5 : 4;
        std::vector<uint32_t> leaf;
        for (int side = 0; side < 2; ++side) for (int t = 1; t + 1 < half; ++t) for (const int v : {0, t, t + 1}) leaf.push_back(static_cast<uint32_t>(side * half + v));
        glBindVertexArray(m_leafVao[i]);
        FillIndices(m_leafIndices[i], leaf, half * 2, kMostLeaves);
    }
    glBindVertexArray(0);
    glGenBuffers(2 * kRings, &m_bladeIndices[0][0]);
    for (int q = 0; q < 2; ++q) for (int r = 0; r < kRings; ++r) {
        const Ring& ring = Rings(q == 0 ? 3 : 2)[r];
        std::vector<uint32_t> blade;
        for (int t = 0; t + 2 < ring.corners; ++t) for (int v = 0; v < 3; ++v) blade.push_back(static_cast<uint32_t>(t + v));
        FillIndices(m_bladeIndices[q][r], blade, ring.corners, ring.blades);
    }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glGenVertexArrays(1, &m_grassVao);
    glGenBuffers(1, &m_patches);
    return true;
}

void Vegetation::Shutdown() {
    for (Shader* s : {&m_grass, &m_leaf, &m_leafDepth}) s->Destroy();
    if (m_grassVao) {
        glDeleteVertexArrays(1, &m_grassVao);
        glDeleteVertexArrays(2, m_leafVao);
        glDeleteBuffers(1, &m_patches);
        glDeleteBuffers(2, m_leafIndices);
        glDeleteBuffers(2 * kRings, &m_bladeIndices[0][0]);
    }
    m_grassVao = m_patches = 0;
}

float Vegetation::LeafLength(const glm::vec3& size, float away, int quality) {
    if (quality < 2) return 0.0f;
    const float widest = std::max({size.x, size.y, size.z});
    const float leaf = std::max(std::clamp(0.05f + 0.010f * widest, 0.055f, 0.13f), away * (quality >= 3 ? 0.0060f : 0.0095f));
    return leaf > widest * 0.22f ? 0.0f : leaf;
}

void Vegetation::Prepare(const std::vector<Part>& grass, const Hills& hills, const std::vector<Part>& leaves, const std::vector<Part>& solid,
                         const glm::vec3& camera, const Frustum& frustum, float grassHeight, const glm::vec2& wind, int quality) {
    for (auto& ring : m_rings) ring.clear();
    m_bushes.clear();
    m_quality = quality;
    m_wind = wind;
    if (quality < 2) return;

    // ---- leaves ----
    m_leafParts = leaves;
    float total = 0.0f;
    for (const Part& p : m_leafParts) {
        const glm::vec3 size(glm::length(glm::vec3(p.model[0])), glm::length(glm::vec3(p.model[1])), glm::length(glm::vec3(p.model[2])));
        const float away = glm::distance(camera, glm::clamp(camera, p.min, p.max)), leaf = LeafLength(size, away, quality);
        if (p.shape < 0 || leaf <= 0.0f || (!p.seen && away > 30.0f)) continue;
        const float area = (size.x * size.y + size.y * size.z + size.z * size.x) * (p.shape == 0 ? 1.05f : 2.0f);
        const float wanted = area * (quality >= 3 ? 2.3f : 1.8f) / (0.27f * leaf * leaf), count = std::min(wanted, quality >= 3 ? static_cast<float>(kMostLeaves) : 12000.0f);
        m_bushes.push_back({&p, static_cast<int>(count), leaf * std::sqrt(wanted / count)});
        if (p.seen) total += count;
    }
    // Fewer but bigger leaves when a whole forest is in view
    const float budget = quality >= 3 ? 110000.0f : 45000.0f, less = std::min(1.0f, budget / std::max(total, 1.0f));
    if (less < 1.0f) for (Bush& b : m_bushes) { b.count = std::max(24, static_cast<int>(static_cast<float>(b.count) * less)); b.leaf /= std::sqrt(less); }
    std::sort(m_bushes.begin(), m_bushes.end(), [&](const Bush& a, const Bush& b) { return a.leaf < b.leaf; });

    // ---- grass ----
    if (grassHeight <= 0.01f || (grass.empty() && !hills.surface)) return;
    const Ring* rings = Rings(quality);
    m_farthest = /* GrassEnd() of ShaderLibSurface.inl */ (quality >= 3 ? 32.0f : 20.0f) * std::clamp(0.6f + grassHeight * 2.0f, 0.7f, 1.6f);
    m_near.clear();
    std::vector<glm::mat4> inverse(solid.size());
    for (size_t i = 0; i < solid.size(); ++i) {
        const Part& s = solid[i];
        const glm::vec3 closest = glm::clamp(camera, s.min, s.max);
        if (s.shape < 0 || glm::distance(glm::vec2(closest.x, closest.z), glm::vec2(camera.x, camera.z)) > m_farthest) continue;
        inverse[i] = glm::inverse(s.model);
        const int x0 = static_cast<int>(std::floor(std::max(s.min.x, camera.x - m_farthest) * 0.5f)), x1 = static_cast<int>(std::floor(std::min(s.max.x, camera.x + m_farthest) * 0.5f));
        const int z0 = static_cast<int>(std::floor(std::max(s.min.z, camera.z - m_farthest) * 0.5f)), z1 = static_cast<int>(std::floor(std::min(s.max.z, camera.z + m_farthest) * 0.5f));
        for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) m_near[Square(x, z)].push_back(static_cast<int>(i));
    }
    const auto spotAt = [](int i) { return (glm::vec2(i % 8, i / 8) + 0.5f) / 8.0f; };
    // One square meter from `corner` on, `y` high there. Leaves out what is covered by other Parts.
    const auto addPatch = [&](glm::vec2 corner, float y, glm::vec2 slope, const glm::vec4& room, uint64_t covered, const glm::vec3& color, float macro, glm::uvec2 ids, uint32_t self = 0) {
        const float low = y + std::min(slope.x, 0.0f) + std::min(slope.y, 0.0f), high = y + std::max(slope.x, 0.0f) + std::max(slope.y, 0.0f);
        const glm::vec3 min(corner.x, low, corner.y), max(corner.x + 1.0f, high + grassHeight * 1.5f, corner.y + 1.0f);
        const float away = glm::distance(camera, glm::clamp(camera, min, max));
        if (away > m_farthest || !frustum.BoxVisible(min - 0.2f, max + 0.2f)) return;
        const auto near = m_near.find(Square(static_cast<int>(std::floor(corner.x * 0.5f)), static_cast<int>(std::floor(corner.y * 0.5f))));
        if (near != m_near.end()) for (const int i : near->second) {
            const Part& s = solid[static_cast<size_t>(i)];
            if (self && s.ids.x == self) continue;
            if (s.max.y < low + 0.01f || s.min.y > high + grassHeight * 0.8f || s.max.x < min.x || s.min.x > max.x || s.max.z < min.z || s.min.z > max.z) continue;
            const glm::mat4& local = inverse[static_cast<size_t>(i)];
            for (int k = 0; k < 64; ++k) {
                if (covered >> k & 1) continue;
                const glm::vec2 at = spotAt(k);
                for (const float up : {0.02f, grassHeight * 0.7f}) {
                    const glm::vec3 q = glm::vec3(local * glm::vec4(corner.x + at.x, y + glm::dot(at, slope) + up, corner.y + at.y, 1.0f));
                    if (s.shape == 0 ? glm::dot(q, q) < 0.25f : std::abs(q.x) < 0.5f && std::abs(q.y) < 0.5f && std::abs(q.z) < 0.5f) { covered |= 1ull << k; break; }
                }
            }
        }
        if (covered == ~0ull) return;
        const uint32_t random = ((static_cast<uint32_t>(static_cast<int>(corner.x)) * 73856093u ^ static_cast<uint32_t>(static_cast<int>(corner.y)) * 19349663u) & 0x007fffffu) | 0x3f800000u; // Any bits, as a number between 1 and 2
        float seed;
        std::memcpy(&seed, &random, sizeof seed);
        int ring = 0;
        while (ring < kRings - 1 && away > m_farthest * rings[ring].end) ++ring;
        m_rings[ring].push_back({glm::vec4(corner, y, seed), glm::vec4(slope, grassHeight, macro), room, glm::vec4(color, 1.0f),
                                 glm::uvec2(static_cast<uint32_t>(covered), static_cast<uint32_t>(covered >> 32)), ids});
    };
    // Whole meters around the camera that touch this rectangle
    const auto eachMeter = [&](glm::vec2 from, glm::vec2 to, auto&& visit) {
        const glm::vec2 eye(camera.x, camera.z);
        const glm::ivec2 a(glm::floor(glm::max(from, eye - m_farthest))), b(glm::floor(glm::min(to, eye + m_farthest)));
        for (int z = a.y; z <= b.y; ++z) for (int x = a.x; x <= b.x; ++x) {
            const glm::vec2 corner(x, z), closest = glm::clamp(eye, corner, corner + 1.0f);
            if (glm::distance(closest, eye) <= m_farthest) visit(corner);
        }
    };

    for (const Part& p : grass) {
        if (p.shape == 0) { // Round hills
            const glm::mat4 local = glm::inverse(p.model);
            const glm::vec3 up(local[1]);
            // How high the hill is there. False next to it and where it is too steep to grow anything.
            const auto top = [&](glm::vec2 at, float& y, glm::vec3& normal) {
                const glm::vec3 from(local * glm::vec4(at.x, 0.0f, at.y, 1.0f));
                const float a = glm::dot(up, up), b = glm::dot(from, up), c = glm::dot(from, from) - 0.25f, d = b * b - a * c;
                if (d <= 0.0f) return false;
                y = (-b + std::sqrt(d)) / a;
                normal = glm::normalize(glm::transpose(glm::mat3(local)) * (from + up * y));
                return normal.y > 0.70f;
            };
            const glm::vec2 middle(p.model[3].x, p.model[3].z);
            eachMeter(glm::vec2(p.min.x, p.min.z), glm::vec2(p.max.x, p.max.z), [&](glm::vec2 corner) {
                float y = 0.0f, there = 0.0f, most = 0.0f;
                glm::vec3 normal(0.0f, 1.0f, 0.0f), ignored;
                glm::vec2 at = corner + 0.5f;
                if (!top(at, y, normal) && !top(at = glm::clamp(middle, corner, corner + 1.0f), y, normal)) return;
                const glm::vec2 slope(-normal.x / normal.y, -normal.z / normal.y);
                float low = y - glm::dot(slope, at - corner) - 0.01f;
                // The piece is flat and the hill is not. Sink it by half of that and leave out what would float in the air.
                bool fits = true;
                for (const glm::vec2 c : {glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(0, 1), glm::vec2(1, 1)}) {
                    if (top(corner + c, there, ignored)) most = std::max(most, low + glm::dot(slope, c) - there);
                    else fits = false;
                }
                low -= std::min(most * 0.5f, 0.07f);
                uint64_t covered = 0;
                if (!fits || most > 0.14f) for (int k = 0; k < 64; ++k) {
                    const glm::vec2 c = spotAt(k);
                    if (!top(corner + c, there, ignored) || low + glm::dot(slope, c) - there > 0.07f) covered |= 1ull << k;
                }
                addPatch(corner, low, slope, glm::vec4(-1.0f, -1.0f, 2.0f, 2.0f), covered, p.color, p.macro, p.ids, p.ids.x);
            });
            continue;
        }
        if (p.shape != 1) continue;
        // The side that looks up
        int axis = 0;
        for (int i = 1; i < 3; ++i) if (std::abs(glm::normalize(glm::vec3(p.model[i])).y) > std::abs(glm::normalize(glm::vec3(p.model[axis])).y)) axis = i;
        const glm::vec3 side = glm::vec3(p.model[axis]) * (p.model[axis].y < 0.0f ? -0.5f : 0.5f), up = glm::normalize(side), top = glm::vec3(p.model[3]) + side;
        if (up.y < 0.6f) continue;
        const glm::vec2 slope(-up.x / up.y, -up.z / up.y), middle(top.x, top.z);
        const glm::vec3 u(p.model[(axis + 1) % 3]), v(p.model[(axis + 2) % 3]), half = glm::abs(u) * 0.5f + glm::abs(v) * 0.5f;
        const float uu = glm::dot(u, u), vv = glm::dot(v, v);
        const bool straight = (std::abs(u.x) < 0.001f * std::sqrt(uu) || std::abs(u.z) < 0.001f * std::sqrt(uu)) && up.y > 0.9999f;
        const glm::vec2 reach(half.x, half.z);
        eachMeter(middle - reach, middle + reach, [&](glm::vec2 corner) {
            const float y = top.y + glm::dot(corner - middle, slope);
            uint64_t covered = 0;
            if (!straight) for (int k = 0; k < 64; ++k) {
                const glm::vec2 at = spotAt(k);
                const glm::vec3 d = glm::vec3(corner.x + at.x, y + glm::dot(at, slope), corner.y + at.y) - top;
                if (std::abs(glm::dot(d, u)) > uu * 0.5f || std::abs(glm::dot(d, v)) > vv * 0.5f) covered |= 1ull << k;
            }
            addPatch(corner, y, slope, glm::vec4(middle - reach - corner, middle + reach - corner), covered, p.color, p.macro, p.ids);
        });
    }

    if (const TerrainSurface& s = hills.surface; s) {
        const glm::vec2 from(s.corner.x, s.corner.z), to = from + s.size;
        const auto lawn = [&](float x, float z) { // How much of the ground is grass
            const glm::vec2 g = glm::clamp((glm::vec2(x, z) - from) / s.cell, glm::vec2(0.0f), glm::vec2(static_cast<float>(s.grid->Resolution() - 1) - 0.001f)), f = glm::fract(g);
            const int gx = static_cast<int>(g.x), gz = static_cast<int>(g.y);
            const auto w = [&](int a, int b) { return static_cast<float>(s.grid->Weights(gx + a, gz + b)[0]); };
            return glm::mix(glm::mix(w(0, 0), w(1, 0), f.x), glm::mix(w(0, 1), w(1, 1), f.x), f.y) / 255.0f;
        };
        eachMeter(from, to - 0.001f, [&](glm::vec2 c) {
            const float a = s.HeightAt(c.x, c.y), b = s.HeightAt(c.x + 1.0f, c.y), d = s.HeightAt(c.x, c.y + 1.0f), e = s.HeightAt(c.x + 1.0f, c.y + 1.0f);
            const glm::vec2 slope((b - a + e - d) * 0.5f, (d - a + e - b) * 0.5f);
            const float y = (a + b + d + e) * 0.25f - (slope.x + slope.y) * 0.5f, upright = 1.0f / std::sqrt(1.0f + glm::dot(slope, slope));
            if (std::max({a, b, d, e}) < hills.waterLevel + 0.05f || upright < 0.70f) return;
            const float corners[4] = {lawn(c.x, c.y), lawn(c.x + 1.0f, c.y), lawn(c.x, c.y + 1.0f), lawn(c.x + 1.0f, c.y + 1.0f)};
            const float most = std::max({corners[0], corners[1], corners[2], corners[3]}), least = std::min({corners[0], corners[1], corners[2], corners[3]});
            if (most < 0.35f) return;
            uint64_t covered = 0;
            if (least < 0.95f || upright < 0.80f || std::min({a, b, d, e}) < hills.waterLevel + 0.15f) for (int k = 0; k < 64; ++k) {
                const glm::vec2 at = spotAt(k);
                const float thick = glm::mix(glm::mix(corners[0], corners[1], at.x), glm::mix(corners[2], corners[3], at.x), at.y) * glm::smoothstep(0.70f, 0.80f, upright);
                const float limit = 0.35f + 0.55f * static_cast<float>((k * 37 + 11) % 64) / 64.0f; // Thins out towards sand and rock
                if (thick < limit || y + glm::dot(at, slope) < hills.waterLevel + 0.10f) covered |= 1ull << k;
            }
            addPatch(c, y - 0.01f, slope, glm::vec4(from - c, to - c), covered, hills.look->LawnColor(c.x + 0.5f, c.y + 0.5f), TerrainRenderer::kLawnMacro, hills.ids);
        });
    }
    for (auto& ring : m_rings) std::sort(ring.begin(), ring.end(), [&](const Patch& a, const Patch& b) {
        const glm::vec2 eye(camera.x, camera.z), p(a.place), q(b.place);
        return glm::dot(p - eye, p - eye) < glm::dot(q - eye, q - eye);
    });
}

void Vegetation::SetBush(const Shader& shader, const Bush& b, float thin) const {
    const Part& p = *b.part;
    shader.Set("uModel", p.model);
    shader.Set("uPartSize", glm::vec3(glm::length(glm::vec3(p.model[0])), glm::length(glm::vec3(p.model[1])), glm::length(glm::vec3(p.model[2]))));
    shader.Set("uLeaves", glm::vec2(b.count, b.leaf));
    shader.Set("uThin", glm::vec2(thin, std::sqrt(thin)));
    shader.Set("uKind", p.shape);
    shader.Set("uSeed", p.ids.x * 2654435u);
    shader.Set("uWind", m_wind);
}

void Vegetation::Draw() const {
    glDisable(GL_CULL_FACE);
    if (!m_bushes.empty()) {
        m_leaf.Use();
        for (const Bush& b : m_bushes) {
            if (!b.part->seen) continue;
            SetBush(m_leaf, b, 1.0f);
            m_leaf.Set("uColor", glm::vec4(b.part->color, b.part->macro));
            glUniform2ui(m_leaf.Location("uIds"), b.part->ids.x, b.part->ids.y);
            const bool round = m_quality >= 3 && b.leaf < 0.10f;
            m_leaf.Set("uCorners", round ? 10 : 8);
            glBindVertexArray(m_leafVao[round ? 0 : 1]);
            glDrawElements(GL_TRIANGLES, b.count * (round ? 18 : 12), GL_UNSIGNED_INT, nullptr);
            FrameStats().Draw(b.count * (round ? 6 : 4));
        }
    }
    const Ring* rings = Rings(m_quality);
    bool bound = false;
    for (int i = 0; i < kRings; ++i) {
        if (m_rings[i].empty()) continue;
        if (!bound) { m_grass.Use(); m_grass.Set("uWind", m_wind); glBindVertexArray(m_grassVao); glBindBuffer(GL_ARRAY_BUFFER, m_patches); bound = true; }
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_rings[i].size() * sizeof(Patch)), m_rings[i].data(), GL_STREAM_DRAW);
        for (GLuint slot = 0; slot < 6; ++slot) {
            glEnableVertexAttribArray(slot);
            glVertexAttribDivisor(slot, 1);
            if (slot < 4) glVertexAttribPointer(slot, 4, GL_FLOAT, GL_FALSE, sizeof(Patch), reinterpret_cast<void*>(static_cast<size_t>(slot) * sizeof(glm::vec4)));
            else glVertexAttribIPointer(slot, 2, GL_UNSIGNED_INT, sizeof(Patch), reinterpret_cast<void*>(offsetof(Patch, covered) + (slot - 4) * sizeof(glm::uvec2)));
        }
        m_grass.Set("uCorners", rings[i].corners);
        m_grass.Set("uKept", i + 1 < kRings ? rings[i + 1].blades : rings[i].blades);
        m_grass.Set("uRing", glm::vec3(m_farthest * rings[i].end, rings[i].width, m_farthest));
        const int triangles = rings[i].blades * (rings[i].corners - 2);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_bladeIndices[m_quality >= 3 ? 0 : 1][i]);
        glDrawElementsInstanced(GL_TRIANGLES, triangles * 3, GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(m_rings[i].size()));
        FrameStats().Draw(triangles, static_cast<int>(m_rings[i].size()));
    }
    glBindVertexArray(0);
    glEnable(GL_CULL_FACE);
}

void Vegetation::DrawShadows(const glm::mat4& sun) const {
    if (m_bushes.empty()) return;
    glDisable(GL_CULL_FACE);
    m_leafDepth.Use();
    m_leafDepth.Set("uTarget", sun);
    m_leafDepth.Set("uCorners", 8);
    glBindVertexArray(m_leafVao[1]);
    const Frustum inside = Frustum::FromMatrix(sun).WithoutNear();
    for (const Bush& b : m_bushes) {
        if (!inside.BoxVisible(b.part->min - 0.4f, b.part->max + 0.4f)) continue;
        constexpr float kThin = 3.0f;
        SetBush(m_leafDepth, b, kThin);
        const int count = static_cast<int>(static_cast<float>(b.count) / kThin);
        glDrawElements(GL_TRIANGLES, count * 12, GL_UNSIGNED_INT, nullptr);
        FrameStats().Draw(count * 4);
    }
    glBindVertexArray(0);
    glEnable(GL_CULL_FACE);
}

} // namespace velvet
