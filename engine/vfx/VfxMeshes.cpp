#include "engine/vfx/VfxMeshes.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace velvet {

namespace {

constexpr float kPi = 3.14159265359f;

// Pairs of vertices along a strip -> triangles
void AddStrip(VfxMeshData& m, int segments) {
    for (int i = 0; i < segments; ++i) {
        const uint32_t b = static_cast<uint32_t>(i * 2);
        m.indices.insert(m.indices.end(), {b, b + 1, b + 3, b, b + 3, b + 2});
    }
}

VfxMeshData Ring(int segments) {
    VfxMeshData m;
    for (int i = 0; i <= segments; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(segments), a = u * 2.0f * kPi;
        const glm::vec3 dir(std::cos(a), 0.0f, std::sin(a));
        m.vertices.push_back({dir, {0, 1, 0}, {u, 0.0f}}); // The vertex shader moves the inner edge
        m.vertices.push_back({dir, {0, 1, 0}, {u, 1.0f}});
    }
    AddStrip(m, segments);
    return m;
}

// Curved crescent of a sword slash
VfxMeshData SlashArc() {
    constexpr int kSegments = 32;
    VfxMeshData m;
    for (int i = 0; i <= kSegments; ++i) {
        const float t = static_cast<float>(i) / kSegments, angle = (t - 0.5f) * (kPi * 1.15f), taper = std::sin(t * kPi);
        const glm::vec3 dir(std::cos(angle), 0.0f, std::sin(angle));
        m.vertices.push_back({dir * (1.0f - 0.55f * taper) - glm::vec3(0, 0.06f * taper, 0), {0, 1, 0}, {t, 0.0f}});
        m.vertices.push_back({dir + glm::vec3(0, 0.08f * taper, 0), {0, 1, 0}, {t, 1.0f}});
    }
    AddStrip(m, kSegments);
    return m;
}

void AddFlatTriangle(VfxMeshData& m, const VfxVertex& a, const VfxVertex& b, const VfxVertex& c) {
    const glm::vec3 n = glm::normalize(glm::cross(b.pos - a.pos, c.pos - a.pos));
    for (const VfxVertex* v : {&a, &b, &c}) {
        m.indices.push_back(static_cast<uint32_t>(m.vertices.size()));
        m.vertices.push_back({v->pos, n, v->uv});
    }
}

// Angular piece of crystal or debris
VfxMeshData Shard() {
    const VfxVertex top{{0, 0.9f, 0}, {}, {0.5f, 1}}, bottom{{0, -0.6f, 0}, {}, {0.5f, 0}};
    const VfxVertex side[] = {{{-0.4f, 0, 0.4f}, {}, {0, 0.5f}}, {{0.4f, 0, 0.4f}, {}, {0.33f, 0.5f}}, {{0.4f, 0, -0.4f}, {}, {0.66f, 0.5f}}, {{-0.4f, 0, -0.4f}, {}, {1, 0.5f}}};
    VfxMeshData m;
    for (int i = 0; i < 4; ++i) {
        AddFlatTriangle(m, top, side[i], side[(i + 1) % 4]);
        AddFlatTriangle(m, bottom, side[(i + 1) % 4], side[i]);
    }
    return m;
}

VfxMeshData Cube() {
    VfxMeshData m;
    for (int axis = 0; axis < 3; ++axis) for (const float sign : {-1.0f, 1.0f}) {
        glm::vec3 n(0.0f), u(0.0f);
        n[axis] = sign;
        u[(axis + 1) % 3] = 0.5f;
        const glm::vec3 v = glm::cross(n, u), at = n * 0.5f;
        const uint32_t b = static_cast<uint32_t>(m.vertices.size());
        m.vertices.insert(m.vertices.end(), {{at - u - v, n, {0, 0}}, {at + u - v, n, {1, 0}}, {at + u + v, n, {1, 1}}, {at - u + v, n, {0, 1}}});
        m.indices.insert(m.indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    return m;
}

VfxMeshData Sphere() {
    constexpr uint32_t kRings = 14, kSectors = 22;
    VfxMeshData m;
    for (uint32_t r = 0; r <= kRings; ++r) for (uint32_t s = 0; s <= kSectors; ++s) {
        const float v = static_cast<float>(r) / kRings, u = static_cast<float>(s) / kSectors, phi = v * kPi, theta = u * 2.0f * kPi;
        const glm::vec3 n(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
        m.vertices.push_back({n * 0.5f, n, {u, v}});
    }
    for (uint32_t r = 0; r < kRings; ++r) for (uint32_t s = 0; s < kSectors; ++s) {
        const uint32_t a = r * (kSectors + 1) + s, b = a + kSectors + 1;
        m.indices.insert(m.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
    }
    return m;
}

// Along x, with flat ends
VfxMeshData Cylinder() {
    constexpr uint32_t kSides = 14;
    VfxMeshData m;
    for (uint32_t i = 0; i <= kSides; ++i) {
        const float u = static_cast<float>(i) / kSides, a = u * 2.0f * kPi;
        const glm::vec3 n(0.0f, std::cos(a), std::sin(a));
        for (const float end : {-0.5f, 0.5f}) m.vertices.push_back({n * 0.5f + glm::vec3(end, 0.0f, 0.0f), n, {end + 0.5f, u}});
    }
    for (uint32_t i = 0; i < kSides * 2; i += 2) m.indices.insert(m.indices.end(), {i, i + 1, i + 3, i, i + 3, i + 2});
    for (const float end : {-1.0f, 1.0f}) {
        const uint32_t b = static_cast<uint32_t>(m.vertices.size());
        for (uint32_t i = 0; i < kSides; ++i) {
            const float a = static_cast<float>(i) / kSides * 2.0f * kPi * end;
            m.vertices.push_back({{end * 0.5f, std::cos(a) * 0.5f, std::sin(a) * 0.5f}, {end, 0.0f, 0.0f}, {std::cos(a) * 0.5f + 0.5f, std::sin(a) * 0.5f + 0.5f}});
        }
        for (uint32_t i = 1; i + 1 < kSides; ++i) m.indices.insert(m.indices.end(), {b, b + i, b + i + 1});
    }
    return m;
}

// Pointed, folded a little along its middle and bent downwards
VfxMeshData Leaf() {
    constexpr int kSegments = 10;
    VfxMeshData m;
    const auto middle = [](float t) { return glm::vec3(0.0f, 0.20f * std::sin(t * kPi) - 0.06f, t - 0.5f); };
    for (const float side : {-1.0f, 1.0f}) {
        const uint32_t first = static_cast<uint32_t>(m.vertices.size());
        const auto edge = [&](float t) {
            const float wide = 0.27f * std::pow(std::sin(std::pow(t, 0.75f) * kPi), 0.85f);
            return middle(t) + glm::vec3(side * wide, wide * 0.35f, 0.0f);
        };
        for (int i = 0; i <= kSegments; ++i) {
            const float t = static_cast<float>(i) / kSegments, inner = std::clamp(t, 0.08f, 0.92f);
            const glm::vec3 along = middle(inner + 0.02f) - middle(inner - 0.02f), across = edge(inner) - middle(inner);
            const glm::vec3 n = glm::normalize(glm::cross(along, across) * side);
            m.vertices.push_back({middle(t), n, {0.5f, t}});
            m.vertices.push_back({edge(t), n, {0.5f + side * 0.5f, t}});
        }
        for (uint32_t i = 0; i < kSegments; ++i) {
            const uint32_t b = first + i * 2;
            m.indices.insert(m.indices.end(), {b, b + 1, b + 3, b, b + 3, b + 2});
        }
    }
    return m;
}

} // namespace

void VfxMeshData::MeasureAreas() {
    areas.clear();
    float sum = 0.0f;
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const glm::vec3 &a = vertices[indices[i]].pos, &b = vertices[indices[i + 1]].pos, &c = vertices[indices[i + 2]].pos;
        sum += glm::length(glm::cross(b - a, c - a));
        areas.push_back(sum);
    }
}

void VfxMeshData::PointOnSurface(float pick, float u, float v, glm::vec3& position, glm::vec3& normal) const {
    if (areas.empty()) return;
    const size_t t = std::min(static_cast<size_t>(std::lower_bound(areas.begin(), areas.end(), pick * areas.back()) - areas.begin()), areas.size() - 1) * 3;
    if (u + v > 1.0f) { u = 1.0f - u; v = 1.0f - v; }
    const VfxVertex &a = vertices[indices[t]], &b = vertices[indices[t + 1]], &c = vertices[indices[t + 2]];
    position = a.pos + (b.pos - a.pos) * u + (c.pos - a.pos) * v;
    const glm::vec3 n = a.normal + (b.normal - a.normal) * u + (c.normal - a.normal) * v;
    normal = glm::dot(n, n) > 1e-8f ? glm::normalize(n) : glm::vec3(0, 1, 0);
}

VfxMeshData BuildVfxMesh(const std::string& name) {
    if (name == "__ring__") return Ring(72);
    if (name == "__rune__") return Ring(6);
    if (name == "__slash_arc__") return SlashArc();
    if (name == "__shard__") return Shard();
    if (name == "__sphere__") return Sphere();
    if (name == "__cube__") return Cube();
    if (name == "__cylinder__") return Cylinder();
    if (name == "__leaf__") return Leaf();
    if (name == "__quad__") {
        VfxMeshData m;
        for (const glm::vec2 uv : {glm::vec2(0, 0), {1, 0}, {1, 1}, {0, 1}}) m.vertices.push_back({{uv.x - 0.5f, uv.y - 0.5f, 0.0f}, {0, 0, 1}, uv});
        m.indices = {0, 1, 2, 0, 2, 3};
        return m;
    }
    return {};
}

} // namespace velvet
