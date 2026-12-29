#pragma once

// What VfxSystemComponent::sizeScale, amountScale and tint do to the layers of an effect

#include <algorithm>
#include <cmath>

#include <glm/glm.hpp>

#include "engine/vfx/VfxTypes.hpp"

namespace velvet::vfx {

// The numbers for a whole effect, whatever a script wrote into them
inline float Factor(float value, float low, float high) { return std::isfinite(value) ? std::clamp(value, low, high) : 1.0f; }
inline float SizeOf(const VfxSystemComponent& c) { return Factor(c.sizeScale, 0.01f, 100.0f); }
inline float SpeedOf(const VfxSystemComponent& c) { return Factor(c.speedScale, 0.0f, 10.0f); }
inline float AmountOf(const VfxSystemComponent& c) { return Factor(c.amountScale, 0.0f, 100.0f); }
inline float BrightnessOf(const VfxSystemComponent& c) { return Factor(c.brightness, 0.0f, 100.0f); }

// Makes every length, speed and force `size` times as big, so the effect looks the same from `size`
// times as far away. Also `amount` times the ribbons and lightning bolts of a layer.
void Adjust(VfxEmitterConfig& e, float size, float amount);

// A layer that only ever makes a single thing, like one flash or one rocket. More of them would not
// look like more, so what comes out of it gets more instead.
bool MakesOne(const VfxEmitterConfig& e);

struct Tint {
    glm::vec3 color{1.0f};  // Linear light, its brightest channel about 1
    float strength = 0.0f;  // 0 = off
    float least = 0.0f;     // How colorful even gray becomes. Above 0 when the whole effect has no color of its own
    bool operator==(const Tint&) const = default;
};
Tint TintOf(const VfxSystemComponent& c);
glm::vec3 Retint(const glm::vec3& linear, const Tint& tint); // The same as in VfxShaders.inl

glm::vec3 LinearHdr(const glm::vec3& srgb); // The hue as sRGB, brightness above 1 as a plain factor
glm::vec3 SrgbHdr(const glm::vec3& linear); // The other way

} // namespace velvet::vfx
