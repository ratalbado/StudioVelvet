#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "engine/terrain/TerrainData.hpp"

namespace velvet {

enum class TerrainTool { None, Raise, Smooth, Flatten, Hills, Erode, Terrace, Paint };
enum class BrushFalloff { Smooth, Sharp, Flat };

struct TerrainBrush {
    static constexpr float kMinRadius = 1.0f, kMaxRadius = 100.0f;

    TerrainTool tool = TerrainTool::None;
    float radius = 16.0f;      // World units
    float strength = 0.5f;     // 0..1, how fast it works. The same at every frame rate.
    BrushFalloff falloff = BrushFalloff::Smooth;
    TerrainLayer layer = TerrainLayer::Grass;
    float terraceHeight = 6.0f;

    float Weight(float distance) const; // 1 in the middle, 0 at the radius
};

// One drag of a brush, from pressing the mouse button to releasing it. Works on a copy with
// fractions, so slow changes add up instead of being lost in the 16 bit heights.
class TerrainStroke {
public:
    // `at` is x and z in the world. `invert`: lower instead of raise, dig instead of build, grass instead of the layer
    void Begin(const TerrainComponent& terrain, const glm::vec3& position, const TerrainBrush& brush, const glm::vec2& at);
    // Moves the brush to `to` within `dt` seconds. Returns the samples that changed.
    TerrainRect Apply(TerrainComponent& terrain, const glm::vec3& position, const TerrainBrush& brush, const glm::vec2& to, bool invert, float dt);
    void End() { *this = TerrainStroke(); }
    bool IsActive() const { return m_active; }

private:
    struct Area { TerrainRect rect; std::vector<float> weights; };

    void Load(const TerrainComponent& terrain);
    void Tick(const TerrainSurface& surface, const TerrainBrush& brush, const glm::vec2& at, bool invert);
    void Erode(const TerrainSurface& surface, const TerrainBrush& brush);
    void Blur(const TerrainRect& rect, int reach);
    float& HeightAt(int x, int z) { return m_heights[static_cast<size_t>(z) * m_resolution + x]; }
    float Random();

    bool m_active = false;
    int m_resolution = 0;
    uint64_t m_version = 0;          // Of the grid the copies belong to
    std::vector<float> m_heights;    // World units above the lowest possible point
    std::vector<glm::vec4> m_splat;  // 0..1
    std::vector<float> m_blurred, m_rows;
    Area m_area;
    glm::vec2 m_at{0.0f};
    float m_flatten = 0.0f;          // Height below the first click
    float m_time = 0.0f;
    uint32_t m_random = 1;
};

} // namespace velvet
