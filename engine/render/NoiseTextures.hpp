#pragma once

#include <glad/gl.h>

namespace velvet {

// Tiling 512x512 RGBA textures made once at startup. The caller deletes them.
GLuint CreateWaterNoise(); // RG: wave slopes, B: focused sunlight, A: softer sunlight
GLuint BuildDetailNoise();
GLuint BuildGrassBlades(); // Lawn from above. R: height, G: tone of the blade, BA: slope // RGB: soft noise of different seeds, A: the finest grain
GLuint BuildCloudNoise();  // R: billows, G: large puffs, B: small puffs, A: wisps

} // namespace velvet
