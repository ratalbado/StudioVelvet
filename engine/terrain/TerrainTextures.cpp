#include "engine/terrain/TerrainTextures.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>

namespace velvet {

namespace {

constexpr int N = TerrainTextures::kDetailSize;

uint32_t Hash(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 0x9E3779B1u ^ y * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return h ^ (h >> 15);
}
float Hash01(uint32_t x, uint32_t y, uint32_t seed) { return static_cast<float>(Hash(x, y, seed) >> 8) / 16777216.0f; }

struct Random {
    uint32_t state;
    float operator()() {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        return static_cast<float>(state >> 8) / 16777216.0f;
    }
    float operator()(float a, float b) { return a + (b - a) * (*this)(); }
};

const std::array<std::array<float, 2>, 256>& Directions() {
    static const auto table = [] {
        std::array<std::array<float, 2>, 256> t{};
        for (size_t i = 0; i < t.size(); ++i) t[i] = {std::cos(static_cast<float>(i) * 0.02454369f), std::sin(static_cast<float>(i) * 0.02454369f)};
        return t;
    }();
    return table;
}

// Gradient noise that repeats after `periodX` and `periodY` units
float Noise(float x, float y, int periodX, int periodY, uint32_t seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    const auto wrap = [](int v, int period) { return static_cast<uint32_t>(((v % period) + period) % period); };
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    const float u = x - fx, v = y - fy;
    static const auto& directions = Directions();
    const auto corner = [&](int cx, int cy) {
        const auto& d = directions[Hash(wrap(ix + cx, periodX), wrap(iy + cy, periodY), seed) >> 24];
        return d[0] * (u - static_cast<float>(cx)) + d[1] * (v - static_cast<float>(cy));
    };
    const auto fade = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    const float a = corner(0, 0), b = corner(1, 0), c = corner(0, 1), d = corner(1, 1), fu = fade(u), fv = fade(v);
    return 1.5f * ((a + (b - a) * fu) + ((c + (d - c) * fu) - (a + (b - a) * fu)) * fv);
}
float Noise(float x, float y, int period, uint32_t seed) { return Noise(x, y, period, period, seed); }
// `u` and `v` go from 0 to 1 over the whole texture
float Fbm(float u, float v, int period, int octaves, uint32_t seed) {
    float sum = 0.0f, amplitude = 0.5f;
    for (int i = 0; i < octaves; ++i, period *= 2, amplitude *= 0.5f)
        sum += amplitude * Noise(u * static_cast<float>(period), v * static_cast<float>(period), period, seed + static_cast<uint32_t>(i));
    return sum;
}
// Distance to the border between cells, 0 on it
float CellBorder(float u, float v, int period, uint32_t seed) {
    const float x = u * static_cast<float>(period), y = v * static_cast<float>(period);
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float first = 9.0f, second = 9.0f;
    for (int cy = -1; cy <= 1; ++cy) {
        for (int cx = -1; cx <= 1; ++cx) {
            const uint32_t wx = static_cast<uint32_t>(((ix + cx) % period + period) % period), wy = static_cast<uint32_t>(((iy + cy) % period + period) % period);
            const float dx = static_cast<float>(ix + cx) + Hash01(wx, wy, seed) - x, dy = static_cast<float>(iy + cy) + Hash01(wx, wy, seed + 1) - y;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d < first) { second = first; first = d; } else second = std::min(second, d);
        }
    }
    return second - first;
}

struct Layer {
    std::vector<float> height = std::vector<float>(static_cast<size_t>(N) * N, 0.0f);
    std::vector<float> tone = std::vector<float>(static_cast<size_t>(N) * N, 0.5f);
    static size_t At(int x, int y) { return static_cast<size_t>(y & (N - 1)) * N + static_cast<size_t>(x & (N - 1)); }
};

// Thousands of bent blades on top of each other, seen from above
Layer Grass() {
    Layer layer;
    Random random{0x1234567u};
    constexpr int kBlades = 13000;
    for (int i = 0; i < kBlades; ++i) {
        const float level = static_cast<float>(i) / kBlades;
        float x = random(0.0f, N), y = random(0.0f, N), angle = random(0.0f, 6.2831853f);
        // Neighbours lean the same way: tufts
        angle = angle * 0.45f + 5.0f * Fbm(x / N, y / N, 5, 2, 90);
        const float length = random(24.0f, 52.0f), width = random(1.0f, 1.9f), bend = random(-0.025f, 0.025f);
        const float tone = random(0.22f, 0.70f) + 0.12f * level + (random() > 0.95f ? 0.22f : 0.0f); // Some are dry
        const int steps = static_cast<int>(length * 1.5f);
        for (int s = 0; s < steps; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(steps), w = width * (1.0f - 0.8f * t * t);
            x += std::cos(angle) * 0.667f;
            y += std::sin(angle) * 0.667f;
            angle += bend * 0.667f;
            const float rise = 0.72f * level + 0.28f * std::sin(t * 2.6f);
            const int reach = static_cast<int>(w) + 1;
            for (int dy = -reach; dy <= reach; ++dy) {
                for (int dx = -reach; dx <= reach; ++dx) {
                    const int px = static_cast<int>(std::floor(x)) + dx, py = static_cast<int>(std::floor(y)) + dy;
                    const float ox = static_cast<float>(px) + 0.5f - x, oy = static_cast<float>(py) + 0.5f - y;
                    const float off = (ox * ox + oy * oy) / (w * w);
                    if (off > 1.0f) continue;
                    const float h = rise - 0.10f * off;
                    const size_t at = Layer::At(px, py);
                    if (h <= layer.height[at]) continue;
                    layer.height[at] = h;
                    layer.tone[at] = tone * (0.72f + 0.42f * t); // Tips catch the light
                }
            }
        }
    }
    return layer;
}

Layer Sand() {
    Layer layer;
    Random random{0x7654321u};
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            const float u = (x + 0.5f) / N, v = (y + 0.5f) / N;
            const float bent = v * 9.0f + 1.15f * Fbm(u, v, 3, 3, 20) + 0.18f * Fbm(u, v, 16, 2, 25);
            const float phase = bent - std::floor(bent); // Wind ripples: slow up, quick down
            const float ripple = phase < 0.68f ? phase / 0.68f : 1.0f - (phase - 0.68f) / 0.32f;
            const float soft = ripple * ripple * (3.0f - 2.0f * ripple), grain = random();
            const float fade = std::clamp(0.55f + 1.3f * Fbm(u, v, 4, 2, 29), 0.12f, 1.0f);
            layer.height[Layer::At(x, y)] = 0.30f + 0.42f * soft * fade + 0.16f * Fbm(u, v, 12, 4, 30) + 0.050f * grain;
            layer.tone[Layer::At(x, y)] = 0.46f + 0.10f * soft * fade + 0.16f * Fbm(u, v, 24, 4, 33) + (grain > 0.965f ? 0.22f : grain < 0.035f ? -0.26f : 0.07f * (grain - 0.5f));
        }
    }
    return layer;
}

Layer Rock() {
    Layer layer;
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            const float u = (x + 0.5f) / N, v = (y + 0.5f) / N;
            const float wu = u + 0.035f * Fbm(u, v, 6, 3, 40), wv = v + 0.035f * Fbm(u, v, 6, 3, 44);
            const float big = CellBorder(wu, wv, 5, 50), small = CellBorder(wu, wv, 13, 60);
            // Only here and there, or it looks like dried mud
            const float broken = std::clamp(0.45f + 1.6f * Fbm(u, v, 3, 2, 47), 0.0f, 1.0f);
            const float cracks = 1.0f - broken * (1.0f - std::min(1.0f, big * 7.0f) * (0.75f + 0.25f * std::min(1.0f, small * 6.0f)));
            float ridges = 0.0f, amplitude = 0.5f;
            for (int i = 0, period = 7; i < 5; ++i, period *= 2, amplitude *= 0.5f)
                ridges += amplitude * (1.0f - 1.7f * std::abs(Noise(wu * static_cast<float>(period), wv * static_cast<float>(period), period, 70u + static_cast<uint32_t>(i))));
            // Steps where slabs broke off
            const float slab = 3.0f * Fbm(wu, wv, 4, 3, 80) + 4.0f, step = slab - std::floor(slab);
            const float slabs = std::floor(slab) + std::min(1.0f, step * 6.0f);
            const float grain = Fbm(u, v, 48, 3, 88);
            layer.height[Layer::At(x, y)] = -0.12f + 0.26f * cracks + 0.42f * ridges + 0.10f * slabs + 0.10f * grain;
            layer.tone[Layer::At(x, y)] = 0.32f + 0.14f * cracks + 0.30f * Fbm(u, v, 4, 6, 84) + 0.14f * ridges + 0.26f * grain;
        }
    }
    return layer;
}

Layer Snow() {
    Layer layer;
    Random random{0x51234u};
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            const float u = (x + 0.5f) / N, v = (y + 0.5f) / N;
            const float drift = Noise(u * 4.0f + 0.6f * Fbm(u, v, 4, 2, 95), v * 9.0f, 4, 9, 97);
            layer.height[Layer::At(x, y)] = 0.55f + 0.17f * drift + 0.20f * Fbm(u, v, 5, 5, 100) + 0.02f * random();
            layer.tone[Layer::At(x, y)] = 0.5f + 0.12f * Fbm(u, v, 8, 5, 110) + 0.05f * (random() - 0.5f);
        }
    }
    return layer;
}

uint8_t Byte(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

void Store(const Layer& layer, float steepness, std::vector<uint8_t>& out) {
    double sum = 0.0;
    for (const float t : layer.tone) sum += t;
    const float level = 0.5f - static_cast<float>(sum / static_cast<double>(layer.tone.size()));
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            const auto h = [&](int dx, int dy) { return layer.height[Layer::At(x + dx, y + dy)]; };
            // Sobel, so that single pixels do not dominate
            const float sx = (h(1, -1) + 2.0f * h(1, 0) + h(1, 1) - h(-1, -1) - 2.0f * h(-1, 0) - h(-1, 1)) * 0.125f;
            const float sy = (h(-1, 1) + 2.0f * h(0, 1) + h(1, 1) - h(-1, -1) - 2.0f * h(0, -1) - h(1, -1)) * 0.125f;
            out.push_back(Byte(0.5f + sx * steepness));
            out.push_back(Byte(0.5f + sy * steepness));
            out.push_back(Byte(layer.height[Layer::At(x, y)]));
            out.push_back(Byte(layer.tone[Layer::At(x, y)] + level));
        }
    }
}

} // namespace

TerrainTextures MakeTerrainTextures() {
    TerrainTextures t;
    Layer sand, rock, snow;
    std::thread threads[] = {std::thread([&] { sand = Sand(); }), std::thread([&] { rock = Rock(); }), std::thread([&] { snow = Snow(); })};
    const Layer grass = Grass();
    for (std::thread& thread : threads) thread.join();
    t.detail.reserve(static_cast<size_t>(N) * N * 4 * 4);
    Store(grass, 2.2f, t.detail);
    Store(sand, 8.0f, t.detail);
    Store(rock, 6.5f, t.detail);
    Store(snow, 9.0f, t.detail);

    constexpr int M = TerrainTextures::kMacroSize;
    t.macro.reserve(static_cast<size_t>(M) * M * 4);
    for (int y = 0; y < M; ++y) {
        for (int x = 0; x < M; ++x) {
            const float u = (x + 0.5f) / M, v = (y + 0.5f) / M;
            for (uint32_t c = 0; c < 4; ++c) t.macro.push_back(Byte(0.5f + 0.85f * Fbm(u, v, 5 + static_cast<int>(c), 5, 200 + 20 * c)));
        }
    }
    return t;
}

} // namespace velvet
