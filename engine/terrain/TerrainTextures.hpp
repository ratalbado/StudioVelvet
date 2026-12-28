#pragma once

#include <cstdint>
#include <vector>

namespace velvet {

// The close-up look of the ground, made by code when the renderer starts. Both repeat seamlessly.
struct TerrainTextures {
    static constexpr int kDetailSize = 512, kDetailLayers = 3; // Sand, rock, snow. Grass is BuildGrassBlades.
    static constexpr int kMacroSize = 256;
    // rg: slope along x and z (128 = level), b: height (dark = cavity), a: tone (128 on average)
    std::vector<uint8_t> detail;
    std::vector<uint8_t> macro; // Four independent soft noises
};
TerrainTextures MakeTerrainTextures();

} // namespace velvet
