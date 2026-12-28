#include "editor/building/TerrainBrush.hpp"

#include <algorithm>
#include <cmath>

#include "editor/building/TerrainGenerator.hpp"
#include "engine/ecs/Components.hpp"

namespace velvet {

namespace {

// Brushes work in steps of fixed length, which is what makes them independent of the frame rate
constexpr float kTick = 1.0f / 60.0f;
constexpr int kMaxTicks = 12; // Per frame. A long hitch must not turn into a mountain.

float Approach(float rate) { return 1.0f - std::exp(-rate * kTick); }

} // namespace

float TerrainBrush::Weight(float distance) const {
    const float t = distance / std::max(radius, 0.001f);
    if (!(t < 1.0f)) return 0.0f;
    switch (falloff) {
        case BrushFalloff::Smooth: { const float s = 1.0f - t * t; return s * s; }
        case BrushFalloff::Sharp:  return (1.0f - t) * (1.0f - t);
        case BrushFalloff::Flat:   return std::min(1.0f, (1.0f - t) * 12.0f); // A narrow edge, or it would tear the ground
    }
    return 0.0f;
}

void TerrainStroke::Load(const TerrainComponent& terrain) {
    const TerrainGrid& grid = *terrain.grid;
    m_resolution = grid.Resolution();
    m_version = grid.Version();
    m_heights.resize(grid.Heights().size());
    m_splat.resize(grid.Splats().size());
    const float step = terrain.maxHeight / 65535.0f;
    for (size_t i = 0; i < m_heights.size(); ++i) {
        m_heights[i] = static_cast<float>(grid.Heights()[i]) * step;
        const auto& s = grid.Splats()[i];
        m_splat[i] = glm::vec4(s[0], s[1], s[2], s[3]) / 255.0f;
    }
}

void TerrainStroke::Begin(const TerrainComponent& terrain, const glm::vec3& position, const TerrainBrush&, const glm::vec2& at) {
    if (!terrain.grid) return;
    Load(terrain);
    m_active = true;
    m_at = at;
    m_time = kTick; // A short click does something too
    m_random = 0x9E3779B9u;
    m_flatten = TerrainSurface(terrain, position).HeightAt(at.x, at.y) - position.y;
}

TerrainRect TerrainStroke::Apply(TerrainComponent& terrain, const glm::vec3& position, const TerrainBrush& brush, const glm::vec2& to, bool invert, float dt) {
    if (!m_active || !terrain.grid) return {};
    if (terrain.grid->Version() != m_version) Load(terrain); // Changed by someone else meanwhile
    const TerrainSurface surface(terrain, position);

    m_time += std::clamp(dt, 0.0f, 1.0f);
    const int ticks = static_cast<int>(m_time / kTick);
    m_time -= static_cast<float>(ticks) * kTick;
    TerrainRect touched;
    const glm::vec2 from = m_at;
    const int used = std::min(ticks, kMaxTicks);
    for (int i = 1; i <= used; ++i) {
        Tick(surface, brush, glm::mix(from, to, static_cast<float>(i) / static_cast<float>(used)), invert);
        touched = touched.United(m_area.rect);
    }
    if (used > 0) m_at = to;
    if (touched.Empty()) return {};

    // Back to bytes. Find out first if anything really differs, so that nothing is copied for nothing.
    const bool paint = brush.tool == TerrainTool::Paint;
    const float toSteps = 65535.0f / terrain.maxHeight;
    const auto quantize = [&](size_t i) { return static_cast<uint16_t>(std::clamp(m_heights[i] * toSteps, 0.0f, 65535.0f) + 0.5f); };
    const auto bytes = [&](size_t i) {
        const glm::vec4& w = m_splat[i];
        int left = 255;
        TerrainGrid::Splat s{};
        for (int k = 3; k > 0; --k) {
            const int v = std::min(static_cast<int>(w[k] * 255.0f + 0.5f), left);
            s[static_cast<size_t>(k)] = static_cast<uint8_t>(v);
            left -= v;
        }
        s[0] = static_cast<uint8_t>(left);
        return s;
    };
    int x0 = m_resolution, z0 = m_resolution, x1 = -1, z1 = -1;
    for (int z = touched.z; z < touched.z + touched.h; ++z) {
        for (int x = touched.x; x < touched.x + touched.w; ++x) {
            const size_t i = terrain.grid->Index(x, z);
            if (paint ? bytes(i) == terrain.grid->Splats()[i] : quantize(i) == terrain.grid->Heights()[i]) continue;
            x0 = std::min(x0, x); x1 = std::max(x1, x);
            z0 = std::min(z0, z); z1 = std::max(z1, z);
        }
    }
    if (x1 < 0) return {};
    const TerrainRect changed{x0, z0, x1 - x0 + 1, z1 - z0 + 1};
    TerrainGrid& grid = EditTerrainGrid(terrain);
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            const size_t i = grid.Index(x, z);
            if (paint) grid.EditSplats()[i] = bytes(i);
            else grid.EditHeights()[i] = quantize(i);
        }
    }
    grid.Touch(changed, !paint, paint);
    m_version = grid.Version();
    return changed;
}

float TerrainStroke::Random() {
    m_random ^= m_random << 13;
    m_random ^= m_random >> 17;
    m_random ^= m_random << 5;
    return static_cast<float>(m_random >> 8) / 16777216.0f;
}

// Box blur of `rect` into m_blurred, first along x and then along z
void TerrainStroke::Blur(const TerrainRect& r, int reach) {
    const TerrainRect wide = TerrainRect{r.x, r.z - reach, r.w, r.h + 2 * reach}.Clamped(m_resolution);
    m_rows.resize(static_cast<size_t>(wide.w) * wide.h);
    m_blurred.resize(static_cast<size_t>(r.w) * r.h);
    const int last = m_resolution - 1;
    const float share = 1.0f / static_cast<float>(2 * reach + 1);
    for (int z = 0; z < wide.h; ++z) {
        for (int x = 0; x < wide.w; ++x) {
            float sum = 0.0f;
            for (int k = -reach; k <= reach; ++k) sum += HeightAt(std::clamp(wide.x + x + k, 0, last), wide.z + z);
            m_rows[static_cast<size_t>(z) * wide.w + x] = sum * share;
        }
    }
    for (int z = 0; z < r.h; ++z) {
        for (int x = 0; x < r.w; ++x) {
            float sum = 0.0f;
            for (int k = -reach; k <= reach; ++k) sum += m_rows[static_cast<size_t>(std::clamp(r.z + z + k, 0, last) - wide.z) * wide.w + x];
            m_blurred[static_cast<size_t>(z) * r.w + x] = sum * share;
        }
    }
}

void TerrainStroke::Tick(const TerrainSurface& surface, const TerrainBrush& brush, const glm::vec2& at, bool invert) {
    m_area.rect = surface.SamplesInRadius(at.x, at.y, brush.radius);
    const TerrainRect r = m_area.rect;
    if (r.Empty()) return;
    m_area.weights.resize(static_cast<size_t>(r.w) * r.h);
    for (int z = 0; z < r.h; ++z) {
        for (int x = 0; x < r.w; ++x) {
            const float wx = surface.corner.x + static_cast<float>(r.x + x) * surface.cell, wz = surface.corner.z + static_cast<float>(r.z + z) * surface.cell;
            m_area.weights[static_cast<size_t>(z) * r.w + x] = brush.Weight(std::hypot(wx - at.x, wz - at.y));
        }
    }

    const float strength = std::clamp(brush.strength, 0.0f, 1.0f);
    if (brush.tool == TerrainTool::Erode) { Erode(surface, brush); return; }
    if (brush.tool == TerrainTool::Smooth) Blur(r, std::clamp(static_cast<int>(brush.radius / surface.cell / 10.0f + 0.5f), 1, 4));

    const float speed = strength * (3.0f + 0.7f * brush.radius) * kTick * (invert ? -1.0f : 1.0f); // Wide brushes make high hills
    const float hillScale = 1.0f / std::max(brush.radius * 0.8f, 3.0f);
    for (int z = 0; z < r.h; ++z) {
        for (int x = 0; x < r.w; ++x) {
            const size_t local = static_cast<size_t>(z) * r.w + x;
            const float w = m_area.weights[local];
            if (w <= 0.0f) continue;
            float& h = HeightAt(r.x + x, r.z + z);
            switch (brush.tool) {
                case TerrainTool::Raise:   h += speed * w; break;
                case TerrainTool::Smooth:  h += (m_blurred[local] - h) * Approach(24.0f * strength * w); break;
                case TerrainTool::Flatten: h += (m_flatten - h) * Approach(10.0f * strength * w); break;
                case TerrainTool::Hills: {
                    const float wx = surface.corner.x + static_cast<float>(r.x + x) * surface.cell, wz = surface.corner.z + static_cast<float>(r.z + z) * surface.cell;
                    h += speed * w * (TerrainNoise(wx * hillScale, wz * hillScale, 5) + 0.12f);
                    break;
                }
                case TerrainTool::Terrace: {
                    const float step = std::max(brush.terraceHeight, 0.5f), t = (h + surface.corner.y) / step, shelf = std::floor(t);
                    const float edge = std::clamp((t - shelf - 0.55f) / 0.4f, 0.0f, 1.0f);
                    const float target = (shelf + edge * edge * (3.0f - 2.0f * edge)) * step - surface.corner.y;
                    h += (target - h) * Approach(6.0f * strength * w);
                    break;
                }
                case TerrainTool::Paint: {
                    glm::vec4 goal(0.0f);
                    goal[invert ? 0 : static_cast<int>(brush.layer)] = 1.0f;
                    glm::vec4& s = m_splat[static_cast<size_t>(r.z + z) * m_resolution + (r.x + x)];
                    s += (goal - s) * Approach(14.0f * strength * w);
                    break;
                }
                case TerrainTool::None: case TerrainTool::Erode: break;
            }
            h = std::clamp(h, 0.0f, surface.maxHeight);
        }
    }
}

// Rain: drops run downhill, take soil along where they are fast and leave it where they slow down
void TerrainStroke::Erode(const TerrainSurface& surface, const TerrainBrush& brush) {
    const TerrainRect r = m_area.rect;
    if (r.w < 3 || r.h < 3) return;
    const float area = 3.14159265f * brush.radius * brush.radius / (surface.cell * surface.cell); // In cells
    const float wanted = area * 0.9f * std::clamp(brush.strength, 0.0f, 1.0f) * kTick + Random();
    const int drops = std::clamp(static_cast<int>(wanted), 0, 400);
    const int last = m_resolution - 1;
    const auto weightAt = [&](int x, int z) {
        x -= r.x; z -= r.z;
        return x < 0 || z < 0 || x >= r.w || z >= r.h ? 0.0f : m_area.weights[static_cast<size_t>(z) * r.w + x];
    };
    for (int n = 0; n < drops; ++n) {
        glm::vec2 p(static_cast<float>(r.x) + Random() * static_cast<float>(r.w - 1), static_cast<float>(r.z) + Random() * static_cast<float>(r.h - 1));
        glm::vec2 direction(0.0f);
        float speed = 1.0f, water = 1.0f, soil = 0.0f;
        for (int life = 0; life < 40; ++life) {
            const int x = static_cast<int>(p.x), z = static_cast<int>(p.y);
            if (x < 0 || z < 0 || x >= last || z >= last) break;
            const float w = weightAt(x, z);
            if (w <= 0.0f) break;
            const float u = p.x - static_cast<float>(x), v = p.y - static_cast<float>(z);
            const float a = HeightAt(x, z), b = HeightAt(x + 1, z), c = HeightAt(x, z + 1), d = HeightAt(x + 1, z + 1);
            const glm::vec2 slope = glm::vec2((b - a) * (1 - v) + (d - c) * v, (c - a) * (1 - u) + (d - b) * u) / surface.cell;
            const float height = a * (1 - u) * (1 - v) + b * u * (1 - v) + c * (1 - u) * v + d * u * v;
            direction = direction * 0.1f - slope * 0.9f;
            const float length = glm::length(direction);
            if (length < 1e-4f) break;
            direction /= length;
            const glm::vec2 next = p + direction;
            if (next.x < 0.0f || next.y < 0.0f || next.x >= static_cast<float>(last) || next.y >= static_cast<float>(last)) break;
            const int nx = static_cast<int>(next.x), nz = static_cast<int>(next.y);
            const float nu = next.x - static_cast<float>(nx), nv = next.y - static_cast<float>(nz);
            const float below = HeightAt(nx, nz) * (1 - nu) * (1 - nv) + HeightAt(nx + 1, nz) * nu * (1 - nv) + HeightAt(nx, nz + 1) * (1 - nu) * nv + HeightAt(nx + 1, nz + 1) * nu * nv;
            const float fall = below - height;
            const float capacity = std::max(-fall / surface.cell, 0.02f) * speed * water * 2.5f * surface.cell;
            // Along the four corners of this cell, by distance
            const auto change = [&](float amount) {
                HeightAt(x, z) += amount * (1 - u) * (1 - v) * weightAt(x, z);
                HeightAt(x + 1, z) += amount * u * (1 - v) * weightAt(x + 1, z);
                HeightAt(x, z + 1) += amount * (1 - u) * v * weightAt(x, z + 1);
                HeightAt(x + 1, z + 1) += amount * u * v * weightAt(x + 1, z + 1);
            };
            if (soil > capacity || fall > 0.0f) {
                const float drop = fall > 0.0f ? std::min(fall, soil) : (soil - capacity) * 0.3f;
                soil -= drop;
                change(drop);
            } else {
                const float take = std::min((capacity - soil) * 0.3f, -fall);
                soil += take;
                change(-take);
            }
            speed = std::sqrt(std::max(speed * speed - fall * 4.0f, 0.0f));
            water *= 0.98f;
            p = next;
        }
    }
    for (int z = r.z; z < r.z + r.h; ++z) for (int x = r.x; x < r.x + r.w; ++x) HeightAt(x, z) = std::clamp(HeightAt(x, z), 0.0f, surface.maxHeight);
}

} // namespace velvet
