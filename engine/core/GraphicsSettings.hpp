#pragma once

#include <cstdint>
#include <string_view>

namespace velvet {

enum class GraphicsQuality : uint8_t { Potato, Low, Medium, High };

const char* GraphicsQualityToString(GraphicsQuality quality);
bool ParseGraphicsQuality(std::string_view text, GraphicsQuality& out); // Case-insensitive

// Player-facing quality limits, shared by game.manifest.json and the Luau `Settings` API.
// These only ever turn effects OFF: a scene whose Lighting has BloomEnabled == false stays
// un-bloomed on High. The defaults (High) leave the scene exactly as authored.
struct GraphicsSettings {
    static constexpr float kMinRenderScale = 0.5f;
    static constexpr int   kMaxParticleLimit = 100000;

    GraphicsQuality quality = GraphicsQuality::High;
    float renderScale     = 1.0f;  // 3D resolution multiplier; the HUD always stays sharp
    bool  shadowsEnabled  = true;
    bool  bloomEnabled    = true;
    bool  outlinesEnabled = true;
    int   maxParticles    = kMaxParticleLimit; // Total live particles across every VfxSystem

    // Display options: SetQuality never changes these two
    bool  vsync      = true;
    bool  fullscreen = false;

    void SetQuality(GraphicsQuality preset);
    void Clamp();

    bool operator==(const GraphicsSettings&) const = default;
};

} // namespace velvet
