#pragma once

#include <cstdint>

#include "engine/terrain/TerrainData.hpp"

namespace velvet {

// One-click landscapes. The same settings give the same terrain on every PC.
enum class TerrainPreset { FrutigerHills, SnowyMountains, Canyon, TropicalIsland, Dunes, Meadow };
inline constexpr int kTerrainPresetCount = 6;

struct TerrainPresetInfo { const char* name; const char* tip; };
const TerrainPresetInfo& GetTerrainPresetInfo(TerrainPreset preset);

struct TerrainRecipe {
    TerrainPreset preset = TerrainPreset::FrutigerHills;
    uint32_t seed = 1;
    float height = 1.0f;     // 0.25 to 2: how tall hills and mountains get
    int resolution = TerrainGrid::kDefaultResolution;
};

// Replaces heights, paint, MaxHeight and water. Keeps WorldSize. `baseY` is the Position.Y of the Terrain.
void GenerateTerrain(TerrainComponent& terrain, const TerrainRecipe& recipe, float baseY);

// Levels the ground to `top` between two corners (x and z), just below it, with soft slopes around.
// Water is lowered so it cannot flood the place.
void MakeClearing(TerrainComponent& terrain, const glm::vec3& position, const glm::vec2& min, const glm::vec2& max, float top);

// Smooth noise around 0, about -1..1, with features one unit wide. Also used by the Noise brush.
float TerrainNoise(float x, float z, uint32_t seed);

} // namespace velvet
