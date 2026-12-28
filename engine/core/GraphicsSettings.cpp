#include "engine/core/GraphicsSettings.hpp"

#include <algorithm>
#include <cctype>

namespace velvet {

const char* GraphicsQualityToString(GraphicsQuality quality) {
    switch (quality) {
        case GraphicsQuality::Potato: return "Potato";
        case GraphicsQuality::Low:    return "Low";
        case GraphicsQuality::Medium: return "Medium";
        case GraphicsQuality::High:   return "High";
    }
    return "High";
}

bool ParseGraphicsQuality(std::string_view text, GraphicsQuality& out) {
    for (GraphicsQuality q : {GraphicsQuality::Potato, GraphicsQuality::Low, GraphicsQuality::Medium, GraphicsQuality::High}) {
        const std::string_view name = GraphicsQualityToString(q);
        const bool same = std::equal(text.begin(), text.end(), name.begin(), name.end(), [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        });
        if (same) { out = q; return true; }
    }
    return false;
}

void GraphicsSettings::SetQuality(GraphicsQuality preset) {
    quality = preset;
    switch (preset) {
        case GraphicsQuality::Potato:
            renderScale = 0.5f;  shadowsEnabled = false; bloomEnabled = false; outlinesEnabled = false; maxParticles = 300;
            break;
        case GraphicsQuality::Low:
            renderScale = 0.7f;  shadowsEnabled = false; bloomEnabled = false; outlinesEnabled = true;  maxParticles = 1000;
            break;
        case GraphicsQuality::Medium:
            renderScale = 0.85f; shadowsEnabled = true;  bloomEnabled = true;  outlinesEnabled = true;  maxParticles = 4000;
            break;
        case GraphicsQuality::High:
            renderScale = 1.0f;  shadowsEnabled = true;  bloomEnabled = true;  outlinesEnabled = true;  maxParticles = kMaxParticleLimit;
            break;
    }
}

void GraphicsSettings::Clamp() {
    if (!(renderScale >= kMinRenderScale)) renderScale = kMinRenderScale; // Also catches NaN
    renderScale  = std::min(renderScale, 1.0f);
    maxParticles = std::clamp(maxParticles, 0, kMaxParticleLimit);
}

} // namespace velvet
