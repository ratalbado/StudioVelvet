#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

namespace {

// Slope of a Smooth key: the mean of its two neighbors' slopes, limited so the curve never overshoots
float SmoothSlope(const VfxCurve& keys, size_t i) {
    if (i == 0 || i + 1 >= keys.size()) return 0.0f;
    const float before = (keys[i].value - keys[i - 1].value) / std::max(keys[i].t - keys[i - 1].t, 1e-5f);
    const float after = (keys[i + 1].value - keys[i].value) / std::max(keys[i + 1].t - keys[i].t, 1e-5f);
    if (before * after <= 0.0f) return 0.0f;
    const float mean = (before + after) * 0.5f, limit = 3.0f * std::min(std::abs(before), std::abs(after));
    return std::clamp(mean, -limit, limit);
}

} // namespace

float EvaluateCurve(const VfxCurve& keys, float t, float fallback) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().t) return keys.front().value;
    if (t >= keys.back().t) return keys.back().value;
    size_t i = 0;
    while (i + 2 < keys.size() && t >= keys[i + 1].t) ++i;
    const VfxCurveKey &a = keys[i], &b = keys[i + 1];
    if (a.mode == VfxKeyMode::Step) return a.value;
    const float span = std::max(b.t - a.t, 1e-5f), x = std::clamp((t - a.t) / span, 0.0f, 1.0f);
    const bool straight = a.mode == VfxKeyMode::Linear, straightEnd = b.mode == VfxKeyMode::Linear || b.mode == VfxKeyMode::Step;
    if (straight && straightEnd) return glm::mix(a.value, b.value, x);
    const float line = (b.value - a.value) / span;
    const float out = straight ? line : a.mode == VfxKeyMode::Free ? a.out : SmoothSlope(keys, i);
    const float in = straightEnd ? line : b.mode == VfxKeyMode::Free ? b.in : SmoothSlope(keys, i + 1);
    const float x2 = x * x, x3 = x2 * x;
    return (2 * x3 - 3 * x2 + 1) * a.value + (x3 - 2 * x2 + x) * span * out + (3 * x2 - 2 * x3) * b.value + (x3 - x2) * span * in;
}

glm::vec4 EvaluateGradient(const std::vector<VfxColorStop>& stops, float t) {
    if (stops.empty()) return glm::vec4(1.0f);
    if (stops.size() == 1 || t <= stops.front().t) return stops.front().rgba;
    if (t >= stops.back().t) return stops.back().rgba;
    size_t i = 0;
    while (i + 2 < stops.size() && t >= stops[i + 1].t) ++i;
    const float span = std::max(stops[i + 1].t - stops[i].t, 1e-5f);
    return glm::mix(stops[i].rgba, stops[i + 1].rgba, std::clamp((t - stops[i].t) / span, 0.0f, 1.0f));
}

VfxCurve MakeVfxCurve(VfxCurvePreset preset, float low, float high) {
    const auto at = [&](float t, float v, VfxKeyMode mode = VfxKeyMode::Smooth, float slope = 0.0f) {
        return VfxCurveKey{t, low + (high - low) * v, mode, slope * (high - low), slope * (high - low)};
    };
    switch (preset) {
        case VfxCurvePreset::Bell:     return {at(0, 0), at(0.5f, 1), at(1, 0)};
        case VfxCurvePreset::EaseOut:  return {at(0, 1, VfxKeyMode::Free, -2.6f), at(1, 0, VfxKeyMode::Free, 0)};
        case VfxCurvePreset::Spike:    return {at(0, 0, VfxKeyMode::Linear), at(0.08f, 1, VfxKeyMode::Free, 0), at(0.35f, 0.2f), at(1, 0)};
        case VfxCurvePreset::Wave:     return {at(0, 0.5f, VfxKeyMode::Free, 5), at(0.17f, 1), at(0.5f, 0), at(0.83f, 1), at(1, 0.5f, VfxKeyMode::Free, -5)};
        case VfxCurvePreset::RampUp:   return {at(0, 0, VfxKeyMode::Linear), at(1, 1, VfxKeyMode::Linear)};
        case VfxCurvePreset::RampDown: return {at(0, 1, VfxKeyMode::Linear), at(1, 0, VfxKeyMode::Linear)};
        case VfxCurvePreset::Flat:     return {at(0, 1, VfxKeyMode::Linear), at(1, 1, VfxKeyMode::Linear)};
    }
    return {};
}

float VfxValue::At(float age01, float random01) const {
    switch (mode) {
        case VfxValueMode::Random: return a + (b - a) * random01;
        case VfxValueMode::Curve:  return EvaluateCurve(curve, age01, a);
        default:                   return a;
    }
}

const VfxPropertyInfo& GetVfxPropertyInfo(VfxProperty property) {
    static constexpr VfxPropertyInfo kInfo[] = {
#define X(name, standard, low, high, help) {#name, standard, low, high, help},
        VFX_PROPERTIES(X)
#undef X
    };
    return kInfo[static_cast<size_t>(property)];
}

const char* VfxForceName(VfxForceType type) {
    static constexpr const char* kNames[] = {"Gravity", "Wind", "Drag", "Curl Noise", "Vortex", "Attractor", "Orbit", "Collision"};
    return kNames[static_cast<size_t>(type)];
}

VfxForce VfxForce::Make(VfxForceType type) {
    VfxForce f;
    f.type = type;
    switch (type) {
        case VfxForceType::Gravity:   break;
        case VfxForceType::Wind:      f.vector = {6, 0, 0}; f.strength = 1.0f; f.syncWind = true; f.frequency = 0.4f; break;
        case VfxForceType::Drag:      f.strength = 1.5f; break;
        case VfxForceType::CurlNoise: f.strength = 3.0f; break;
        case VfxForceType::Vortex:    f.vector = {0, 1, 0}; f.strength = 8.0f; f.pull = 2.0f; break;
        case VfxForceType::Attractor: f.strength = 12.0f; f.radius = 12.0f; break;
        case VfxForceType::Orbit:     f.vector = {0, 1, 0}; f.strength = 120.0f; break;
        case VfxForceType::Collision: break;
    }
    return f;
}

} // namespace velvet
