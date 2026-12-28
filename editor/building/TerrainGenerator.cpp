#include "editor/building/TerrainGenerator.hpp"

#include <algorithm>
#include <cmath>

#include "engine/ecs/Components.hpp"

namespace velvet {

namespace {

struct Noise { float value, dx, dz; };

glm::vec2 Gradient(int x, int z, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 0x9E3779B1u ^ static_cast<uint32_t>(z) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    h ^= h >> 15;
    const float angle = static_cast<float>(h & 0xFFFF) * (6.2831853f / 65536.0f);
    return {std::cos(angle), std::sin(angle)};
}

// Gradient noise with its slope (Quilez)
Noise Perlin(float x, float z, uint32_t seed) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    const float u = x - fx, v = z - fz;
    const auto fade = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    const auto slope = [](float t) { return 30.0f * t * t * (t * (t - 2.0f) + 1.0f); };
    const glm::vec2 ga = Gradient(ix, iz, seed), gb = Gradient(ix + 1, iz, seed), gc = Gradient(ix, iz + 1, seed), gd = Gradient(ix + 1, iz + 1, seed);
    const float a = ga.x * u + ga.y * v, b = gb.x * (u - 1) + gb.y * v, c = gc.x * u + gc.y * (v - 1), d = gd.x * (u - 1) + gd.y * (v - 1);
    const float fu = fade(u), fv = fade(v), su = slope(u), sv = slope(v), k = a - b - c + d;
    constexpr float kGain = 1.5f;
    return {kGain * (a + fu * (b - a) + fv * (c - a) + fu * fv * k),
            kGain * (ga.x + fu * (gb.x - ga.x) + fv * (gc.x - ga.x) + fu * fv * (ga.x - gb.x - gc.x + gd.x) + su * (b - a + fv * k)),
            kGain * (ga.y + fu * (gb.y - ga.y) + fv * (gc.y - ga.y) + fu * fv * (ga.y - gb.y - gc.y + gd.y) + sv * (c - a + fu * k))};
}

float Fbm(float x, float z, uint32_t seed, int octaves) {
    float sum = 0.0f, amplitude = 1.0f, total = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amplitude * Perlin(x, z, seed + static_cast<uint32_t>(i) * 17u).value;
        total += amplitude;
        amplitude *= 0.5f;
        const float nx = 1.6f * x - 1.2f * z + 13.7f; // Turned, so the grid never lines up
        z = 1.2f * x + 1.6f * z - 7.3f;
        x = nx;
    }
    return sum / total;
}

// Mountains: detail fades out where the ground is steep, as if rain had carried it into the valleys
float Eroded(float x, float z, uint32_t seed, int octaves) {
    float sum = 0.0f, amplitude = 1.0f, dx = 0.0f, dz = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        const Noise n = Perlin(x, z, seed + static_cast<uint32_t>(i) * 31u);
        dx += n.dx; dz += n.dz;
        sum += amplitude * (1.0f - std::abs(n.value) * 1.6f) / (1.0f + 0.45f * (dx * dx + dz * dz));
        amplitude *= 0.48f;
        const float nx = 1.6f * x - 1.2f * z + 5.1f;
        z = 1.2f * x + 1.6f * z + 9.2f;
        x = nx;
    }
    return sum;
}

float Mix(float a, float b, float t) { return a + (b - a) * t; }
float Smooth(float edge0, float edge1, float v) {
    const float t = std::clamp((v - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// The larger of both with a rounded transition `k` wide
float SoftMax(float a, float b, float k) { const float h = std::max(k - std::abs(a - b), 0.0f) / k; return std::max(a, b) + h * h * k * 0.25f; }

struct Plan {
    float maxHeight = 100.0f;
    bool water = false;
    float waterLevel = -4.0f;
    float snowLine = 1e9f;    // World Y
    float sandBelow = -1e9f;  // World Y of the highest beach
    bool desert = false;
    bool gentle = false;      // Grass everywhere, also on the slopes
};

// World Y of the ground at (x, z), in world units from the middle. `s` is 1 for a 512 wide world.
float GroundY(TerrainPreset preset, float x, float z, float s, float size, uint32_t seed, float tall) {
    const float distance = std::hypot(x, z);
    const float u = x / s, v = z / s;
    switch (preset) {
        case TerrainPreset::FrutigerHills: {
            // Big round hills like the famous wallpaper
            const float broad = Perlin(u / 150.0f, v / 150.0f, seed).value, middle = Perlin(u / 74.0f + 5.2f, v / 74.0f, seed + 1).value;
            float y = 9.0f + (12.5f * broad + 5.0f * middle) * tall + 0.45f * Perlin(u / 21.0f, v / 21.0f, seed + 2).value;
            y += 16.0f * tall * Smooth(150.0f, 256.0f, std::hypot(u, v)) * (0.6f + 0.4f * broad); // Higher ground around the valley
            y = SoftMax(y, 2.6f, 7.0f);
            // A calm place to build and spawn on in the middle
            y = Mix(2.4f + 0.3f * middle, y, Smooth(12.0f, 70.0f, std::hypot(u, v)));
            const float lx = u + 56.0f, lz = v + 84.0f; // In view of the default camera
            const float shore = 62.0f + 15.0f * Perlin(u / 55.0f, v / 55.0f, seed + 3).value + 4.0f * Perlin(u / 17.0f, v / 17.0f, seed + 4).value;
            const float d = std::hypot(lx * 0.82f + lz * 0.18f, lz * 1.05f - lx * 0.1f) / shore;
            const float bed = -7.5f + 1.2f * middle;
            // Beach: the ground levels off before it dips below the water
            y = Mix(1.1f, y, Smooth(1.02f, 1.75f, d));
            return Mix(bed, y, Smooth(0.45f, 1.12f, d));
        }
        case TerrainPreset::SnowyMountains: {
            const float wx = u + 26.0f * Perlin(u / 120.0f, v / 120.0f, seed + 9).value, wz = v + 26.0f * Perlin(u / 120.0f + 3.0f, v / 120.0f, seed + 10).value;
            const float ridge = Eroded(wx / 175.0f, wz / 175.0f, seed, 7);
            const float range = 0.5f + 0.5f * Perlin(u / 260.0f, v / 260.0f, seed + 5).value;
            const float massif = Smooth(38.0f, 175.0f, std::hypot(u, v) + 22.0f * Perlin(u / 60.0f, v / 60.0f, seed + 6).value);
            const float valley = 2.5f + 2.2f * Fbm(u / 60.0f, v / 60.0f, seed + 7, 4);
            return valley + massif * tall * std::max(0.0f, ridge - 0.18f) * Mix(62.0f, 112.0f, range);
        }
        case TerrainPreset::Canyon: {
            const float wx = u + 34.0f * Fbm(u / 95.0f, v / 95.0f, seed + 1, 3), wz = v + 34.0f * Fbm(u / 95.0f + 7.0f, v / 95.0f, seed + 2, 3);
            // The river winds along z
            const float river = std::abs(wx + 42.0f * std::sin(wz / 62.0f) + 48.0f);
            const float open = Smooth(20.0f, 120.0f, river) + 0.35f * Fbm(wx / 70.0f, wz / 70.0f, seed + 3, 4);
            float steps = std::clamp(open, 0.0f, 1.25f) * 4.0f; // Mesas: flat shelves with cliffs in between
            const float shelf = std::floor(steps);
            steps = shelf + Smooth(0.62f, 0.98f, steps - shelf);
            float y = 2.0f + steps * 12.5f * tall + 1.1f * Fbm(u / 24.0f, v / 24.0f, seed + 4, 4);
            y = Mix(-5.0f, y, Smooth(7.0f, 22.0f, river));
            return y;
        }
        case TerrainPreset::TropicalIsland: {
            const float shape = distance / (size * 0.5f) + 0.16f * Fbm(u / 85.0f, v / 85.0f, seed + 1, 4);
            const float land = 1.0f - Smooth(0.30f, 0.74f, shape);
            const float peak = std::max(0.0f, Eroded(u / 120.0f + 0.3f, v / 120.0f + 0.4f, seed, 6)) * Smooth(0.52f, 1.0f, land);
            const float hills = 2.2f * Fbm(u / 48.0f, v / 48.0f, seed + 2, 4) * land;
            const float volcano = 30.0f * tall * std::exp(-(std::pow(u - 38.0f, 2.0f) + std::pow(v + 52.0f, 2.0f)) / 2600.0f);
            return Mix(-14.0f, 4.2f, land) + hills + (peak * 9.0f * tall + volcano) * Smooth(0.35f, 0.85f, land);
        }
        case TerrainPreset::Dunes: {
            // Long crests across the wind, gentle on one side and steep on the other
            const float wx = u + 28.0f * Perlin(u / 130.0f, v / 130.0f, seed).value + 9.0f * Perlin(u / 45.0f, v / 45.0f, seed + 1).value;
            const auto dune = [](float t) { t -= std::floor(t); return t < 0.72f ? Smooth(0.0f, 1.0f, t / 0.72f) : 1.0f - Smooth(0.0f, 1.0f, (t - 0.72f) / 0.28f); };
            const float strength = 0.55f + 0.45f * Perlin(u / 110.0f, v / 110.0f, seed + 2).value;
            const float big = dune((wx + 0.32f * v) / 78.0f) * strength, small = dune((wx - 0.2f * v) / 31.0f + 0.4f);
            return 1.0f + (13.0f * big + 2.0f * small * (1.0f - big)) * tall + 5.0f * tall * Perlin(u / 210.0f, v / 210.0f, seed + 3).value;
        }
        case TerrainPreset::Meadow:
            return 0.4f + (1.6f * Fbm(u / 90.0f, v / 90.0f, seed, 3) + 0.16f * Perlin(u / 14.0f, v / 14.0f, seed + 1).value) * tall;
    }
    return 0.0f;
}

Plan PlanFor(TerrainPreset preset, float tall) {
    Plan p;
    switch (preset) {
        case TerrainPreset::FrutigerHills:  p.gentle = true; p.water = true; p.waterLevel = 0.0f; p.sandBelow = 0.75f; break;
        case TerrainPreset::SnowyMountains: p.maxHeight = 220.0f; p.snowLine = 46.0f * std::max(tall, 0.6f); break;
        case TerrainPreset::Canyon:         p.maxHeight = 140.0f; p.water = true; p.waterLevel = -1.5f; p.sandBelow = 1.4f; break;
        case TerrainPreset::TropicalIsland: p.water = true; p.waterLevel = 0.0f; p.sandBelow = 2.3f; break;
        case TerrainPreset::Dunes:          p.desert = true; break;
        case TerrainPreset::Meadow:         p.gentle = true; break;
    }
    return p;
}

} // namespace

float TerrainNoise(float x, float z, uint32_t seed) { return Fbm(x, z, seed, 4); }

const TerrainPresetInfo& GetTerrainPresetInfo(TerrainPreset preset) {
    static constexpr TerrainPresetInfo kInfo[kTerrainPresetCount] = {
        {"Frutiger Rolling Hills & Lake", "Round green hills, a clear lake and a sandy shore"},
        {"Snowy Mountains", "Steep, eroded mountains with snow around a green valley"},
        {"River Canyon", "Flat-topped cliffs in steps along a winding river"},
        {"Tropical Island", "One island with wide beaches in the middle of the sea"},
        {"Sand Dunes", "A desert with long, wind-shaped dunes"},
        {"Flat Meadow", "Almost level grass, ready to build on"},
    };
    return kInfo[std::clamp(static_cast<int>(preset), 0, kTerrainPresetCount - 1)];
}

void GenerateTerrain(TerrainComponent& terrain, const TerrainRecipe& recipe, float baseY) {
    const float tall = std::clamp(recipe.height, 0.25f, 2.0f);
    const Plan plan = PlanFor(recipe.preset, tall);
    // Room for tall settings. Never less than what lies below y = 0 plus some ground.
    terrain.maxHeight = std::clamp(plan.maxHeight * std::max(1.0f, tall) + std::max(0.0f, -20.0f - baseY), kMinTerrainHeight, kMaxTerrainHeight);
    terrain.waterEnabled = plan.water;
    if (plan.water) terrain.waterLevel = plan.waterLevel;

    auto grid = std::make_shared<TerrainGrid>(recipe.resolution);
    const int res = grid->Resolution();
    const float size = terrain.worldSize, cell = size / static_cast<float>(res - 1), scale = size / 512.0f;
    std::vector<float> ground(static_cast<size_t>(res) * res); // World Y
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const float wx = static_cast<float>(x) * cell - size * 0.5f, wz = static_cast<float>(z) * cell - size * 0.5f;
            const float y = GroundY(recipe.preset, wx, wz, scale, size, recipe.seed, tall);
            ground[grid->Index(x, z)] = y;
            grid->EditHeights()[grid->Index(x, z)] = static_cast<uint16_t>(std::clamp((y - baseY) / terrain.maxHeight, 0.0f, 1.0f) * 65535.0f + 0.5f);
        }
    }

    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const int x0 = std::max(x - 1, 0), x1 = std::min(x + 1, res - 1), z0 = std::max(z - 1, 0), z1 = std::min(z + 1, res - 1);
            const float sx = (ground[grid->Index(x1, z)] - ground[grid->Index(x0, z)]) / (static_cast<float>(x1 - x0) * cell);
            const float sz = (ground[grid->Index(x, z1)] - ground[grid->Index(x, z0)]) / (static_cast<float>(z1 - z0) * cell);
            const float slope = std::hypot(sx, sz), y = ground[grid->Index(x, z)];
            const float wx = static_cast<float>(x) * cell, wz = static_cast<float>(z) * cell;
            const float patch = Fbm(wx / 23.0f, wz / 23.0f, recipe.seed + 77, 4);

            float sand = plan.desert ? 1.0f - 0.55f * Smooth(0.35f, 0.7f, patch) * Smooth(0.35f, 0.1f, slope) : 1.0f - Smooth(plan.sandBelow - 0.5f, plan.sandBelow + 0.9f, y + 0.9f * patch);
            float rock = Smooth(0.84f, 1.16f, slope + 0.22f * patch); // Soil and grass hold on up to 40 degrees
            if (plan.desert || plan.gentle) rock = 0.0f;
            const float snow = Smooth(plan.snowLine - 7.0f, plan.snowLine + 9.0f, y + 13.0f * patch) * (1.0f - Smooth(1.25f, 2.1f, slope));
            sand *= 1.0f - rock;
            // Snow lies on top of everything, sand and rock replace grass
            const float s = std::clamp(snow, 0.0f, 1.0f), r = rock * (1.0f - s), a = std::clamp(sand, 0.0f, 1.0f) * (1.0f - s);
            const int snowByte = static_cast<int>(s * 255.0f + 0.5f);
            const int rockByte = std::min(static_cast<int>(r * 255.0f + 0.5f), 255 - snowByte);
            const int sandByte = std::min(static_cast<int>(a * 255.0f + 0.5f), 255 - snowByte - rockByte);
            grid->EditSplats()[grid->Index(x, z)] = {static_cast<uint8_t>(255 - snowByte - rockByte - sandByte), static_cast<uint8_t>(sandByte),
                                                     static_cast<uint8_t>(rockByte), static_cast<uint8_t>(snowByte)};
        }
    }
    grid->Touch({0, 0, res, res}, true, true);
    terrain.grid = std::move(grid);
}

void MakeClearing(TerrainComponent& terrain, const glm::vec3& position, const glm::vec2& min, const glm::vec2& max, float top) {
    TerrainGrid& grid = EditTerrainGrid(terrain);
    const TerrainSurface surface(terrain, position);
    const int res = grid.Resolution();
    const float soft = std::max(28.0f * surface.size / 512.0f, 12.0f);
    const auto sample = [&](float v, float corner) { return std::clamp(static_cast<int>((v - corner) / surface.cell), 0, res - 1); };
    const TerrainRect rect = TerrainRect{sample(min.x - soft, surface.corner.x), sample(min.y - soft, surface.corner.z),
                                         static_cast<int>((max.x - min.x + 2.0f * soft) / surface.cell) + 2, static_cast<int>((max.y - min.y + 2.0f * soft) / surface.cell) + 2}.Clamped(res);
    const TerrainGrid::Splat ground = grid.Weights(sample((min.x + max.x) * 0.5f, surface.corner.x), sample((min.y + max.y) * 0.5f, surface.corner.z))[1] > 127 ? TerrainGrid::Splat{0, 255, 0, 0} : TerrainGrid::Splat{255, 0, 0, 0};
    for (int z = rect.z; z < rect.z + rect.h; ++z) {
        for (int x = rect.x; x < rect.x + rect.w; ++x) {
            const glm::vec2 p(surface.corner.x + static_cast<float>(x) * surface.cell, surface.corner.z + static_cast<float>(z) * surface.cell);
            const float away = glm::length(glm::max(glm::max(min - p, p - max), glm::vec2(0.0f)));
            const glm::vec2 inside = glm::min(p - min, max - p);
            const float level = top - (std::min(inside.x, inside.y) < surface.cell ? 0.05f : 0.6f); // Lower under the Part, so the two never flicker
            const float blend = Smooth(soft, 0.0f, away);
            const size_t i = grid.Index(x, z);
            const float y = Mix(surface.SampleY(x, z), level, blend);
            grid.EditHeights()[i] = static_cast<uint16_t>(std::clamp((y - surface.corner.y) / surface.heightStep, 0.0f, 65535.0f) + 0.5f);
            if (blend > 0.5f) grid.EditSplats()[i] = ground;
        }
    }
    grid.Touch(rect, true, true);
    terrain.waterLevel = std::min(terrain.waterLevel, top - 1.2f);
}

} // namespace velvet
