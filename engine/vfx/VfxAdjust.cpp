#include "engine/vfx/VfxAdjust.hpp"

namespace velvet::vfx {

namespace {

constexpr int kMaxStrips = 16; // Ribbons or bolts of one layer

void Multiply(VfxValue& v, float k) {
    v.a *= k;
    v.b *= k;
    for (VfxCurveKey& key : v.curve) { key.value *= k; key.in *= k; key.out *= k; }
}

} // namespace

void Adjust(VfxEmitterConfig& e, float size, float amount) {
    if (amount != 1.0f) {
        const auto more = [&](int count) { return std::clamp(static_cast<int>(std::lround(static_cast<float>(count) * amount)), 1, kMaxStrips); };
        if (e.strands > 1 || e.rendererType == VfxRendererType::Beam) e.strands = more(e.strands);
        if (e.beamBranches > 0) e.beamBranches = more(e.beamBranches);
    }
    if (size == 1.0f) return;

    for (float* length : {&e.shapeRadius, &e.shapeInnerRadius, &e.pathRadius, &e.pathRise, &e.speedMin, &e.speedMax, &e.sizeMin, &e.sizeMax,
                          &e.softFadeDistance, &e.ribbonWidth, &e.ribbonMinSegmentDist, &e.beamNoise, &e.beamArc}) *length *= size;
    e.shapeBoxExtents *= size;
    for (float* perLength : {&e.spawnPerMeter, &e.stretchFactor, &e.ribbonUvTile, &e.beamNoiseFrequency}) *perLength /= size;
    if (e.blendMode == VfxBlendMode::Distortion) e.distortionStrength *= size;

    const auto place = [&](VfxAnchor& a) { if (a.kind == VfxAnchorKind::Emitter || a.kind == VfxAnchorKind::Target) a.offset *= size; };
    place(e.origin);
    place(e.beamStart);
    place(e.beamEnd);
    for (VfxForce& f : e.forces) {
        place(f.anchor);
        f.vector *= size;
        f.radius *= size;
        f.killRadius *= size;
        f.lift *= size;
        if (f.type == VfxForceType::Vortex) f.pull *= size;
        if (f.type == VfxForceType::CurlNoise || f.type == VfxForceType::Vortex || f.type == VfxForceType::Attractor) Multiply(f.strength, size);
    }
}

bool MakesOne(const VfxEmitterConfig& e) {
    return e.spawnRate <= 0.0f && e.spawnPerMeter <= 0.0f && !e.bursts.empty() && std::all_of(e.bursts.begin(), e.bursts.end(), [](const VfxBurst& b) { return b.count <= 1; });
}

// -------------------------------------------------------------------- colors ---

glm::vec3 LinearHdr(const glm::vec3& srgb) {
    const float bright = std::max({srgb.x, srgb.y, srgb.z, 1.0f});
    glm::vec3 out;
    for (int i = 0; i < 3; ++i) {
        const float c = std::max(srgb[i], 0.0f) / bright;
        out[i] = (c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f)) * bright;
    }
    return out;
}

glm::vec3 SrgbHdr(const glm::vec3& linear) {
    const float bright = std::max({linear.x, linear.y, linear.z, 1.0f});
    glm::vec3 out;
    for (int i = 0; i < 3; ++i) {
        const float c = std::max(linear[i], 0.0f) / bright;
        out[i] = (c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f) * bright;
    }
    return out;
}

Tint TintOf(const VfxSystemComponent& c) {
    Tint out;
    out.strength = std::isfinite(c.tintStrength) ? std::clamp(c.tintStrength, 0.0f, 1.0f) : 0.0f;
    if (out.strength <= 0.0f) return {};

    // White snow has no color that could change, so it takes the new one as a whole
    float colorful = 0.0f;
    bool pictures = false;
    for (const VfxEmitterConfig& e : c.emitters) {
        if (e.blendMode == VfxBlendMode::Distortion || e.blendMode == VfxBlendMode::Multiply) continue;
        pictures |= !e.texturePath.empty() || !e.rampTexPath.empty(); // Their colors are not known here
        for (const VfxColorStop& stop : e.colorOverLife) {
            const float high = std::max({stop.rgba.r, stop.rgba.g, stop.rgba.b}), low = std::min({stop.rgba.r, stop.rgba.g, stop.rgba.b});
            if (high > 0.05f && stop.rgba.a > 0.02f) colorful = std::max(colorful, (high - low) / high);
        }
    }
    out.least = (pictures ? 0.55f : 0.85f) * (1.0f - glm::smoothstep(0.15f, 0.40f, colorful));

    const glm::vec3 wanted = LinearHdr(glm::clamp(c.tint, glm::vec3(0.0f), glm::vec3(1.0f)));
    const float high = std::max({wanted.x, wanted.y, wanted.z});
    const glm::vec3 hue = high > 0.0001f ? wanted / high : glm::vec3(1.0f);
    out.color = hue * std::sqrt(high); // Dark ones dim the effect
    return out;
}

glm::vec3 Retint(const glm::vec3& c, const Tint& tint) {
    const float high = std::max({c.x, c.y, c.z});
    if (tint.strength <= 0.0f || high < 0.00001f) return c;
    // Yellow is the hot part of a flame: it turns into a paler shade than orange and red do
    const float hot = std::clamp((std::min(c.x, c.y) - c.z) / high, 0.0f, 1.0f);
    const float gray = 1.0f - (high - std::min({c.x, c.y, c.z})) / high * (1.0f - 0.35f * hot);
    // Bright light shows less of its color on the screen, so there it gets more. Smoke does not.
    const float color = std::max(1.0f - gray * glm::mix(1.0f, gray, std::min(high, 1.0f)), tint.least);
    return glm::mix(c, high * glm::mix(glm::vec3(1.0f), tint.color, color), tint.strength);
}

} // namespace velvet::vfx
