#pragma once

// Short ways to write down an effect in code, for VfxPresets*.cpp only

#include "engine/vfx/VfxTypes.hpp"

namespace velvet::presets {

using Shape = VfxSpawnShape;
using Force = VfxForceType;
using Trigger = VfxSubEmitterTrigger;
using P = VfxProperty;
constexpr VfxKeyMode kSmooth = VfxKeyMode::Smooth;

inline VfxEmitterConfig& Add(VfxSystemComponent& s, const char* name, VfxRendererType type, VfxBlendMode blend) {
    VfxEmitterConfig& e = s.emitters.emplace_back();
    e.name = name;
    e.rendererType = type;
    e.blendMode = blend;
    e.spawnRate = 0.0f;
    e.dissolveEnabled = false;
    e.dirSpreadDeg = 0.0f;
    return e;
}
inline VfxEmitterConfig& Sprites(VfxSystemComponent& s, const char* name, VfxBlendMode blend, int shape) {
    VfxEmitterConfig& e = Add(s, name, VfxRendererType::Sprite, blend);
    e.proceduralShape = shape;
    return e;
}
inline void Life(VfxEmitterConfig& e, float low, float high) { e.lifetimeMin = low; e.lifetimeMax = high; }
inline void Speed(VfxEmitterConfig& e, float low, float high) { e.speedMin = low; e.speedMax = high; }
inline void Size(VfxEmitterConfig& e, float low, float high) { e.sizeMin = low; e.sizeMax = high; }
inline void Once(VfxEmitterConfig& e, float time, int count) { e.bursts.push_back({time, count, 1, 1.0f}); }
inline void Dissolve(VfxEmitterConfig& e, VfxCurve curve, glm::vec3 edge, float width = 0.14f) {
    e.dissolveEnabled = true;
    e.dissolveOverLife = std::move(curve);
    e.dissolveEdgeColor = edge;
    e.dissolveEdgeWidth = width;
}
inline void Spin(VfxEmitterConfig& e, float degrees) {
    e.rotationMax.z = 360.0f;
    e.angVelMin.z = -degrees;
    e.angVelMax.z = degrees;
}
inline void Lit(VfxEmitterConfig& e, float roughness, float iridescence = 0.0f) {
    e.litParticles = true;
    e.roughness = roughness;
    e.iridescence = iridescence;
    e.emissiveBoost = 0.0f;
}

// In VfxPresetsMore.cpp
VfxSystemComponent Explosion();
VfxSystemComponent Campfire();
VfxSystemComponent Smoke();
VfxSystemComponent Fireworks();
VfxSystemComponent Confetti();
VfxSystemComponent CoinPickup();
VfxSystemComponent MagicCircle();
VfxSystemComponent DustPuff();
VfxSystemComponent WaterSplash();
VfxSystemComponent WaterMotes();
VfxSystemComponent Rain();
VfxSystemComponent Snow();
VfxSystemComponent Fireflies();
VfxSystemComponent DriftingLeaves();
VfxSystemComponent LightRibbons();
VfxSystemComponent BokehLights();

} // namespace velvet::presets
