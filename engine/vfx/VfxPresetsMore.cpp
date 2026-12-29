#include "engine/vfx/VfxPresetParts.hpp"

namespace velvet::presets {

namespace {

VfxSystemComponent Named(const char* name, float duration, float prewarm = 0.0f) {
    VfxSystemComponent s;
    s.presetPath = name;
    s.duration = duration;
    s.prewarm = prewarm;
    return s;
}

VfxForce& Curl(VfxEmitterConfig& e, float strength, float frequency, float scroll = 0.3f) {
    VfxForce& f = e.AddForce(Force::CurlNoise);
    f.strength = strength;
    f.frequency = frequency;
    f.scrollSpeed = scroll;
    return f;
}
void Fall(VfxEmitterConfig& e, float acceleration) { e.AddForce(Force::Gravity).vector = {0, -acceleration, 0}; }
void Slow(VfxEmitterConfig& e, float drag) { e.AddForce(Force::Drag).strength = drag; }

// Fades in and out, `alpha` in between
std::vector<VfxColorStop> Fade(const glm::vec3& color, float alpha, float in = 0.2f, float out = 0.75f) {
    return {{0, {color, 0}}, {in, {color, alpha}}, {out, {color, alpha}}, {1, {color, 0}}};
}

} // namespace

// ---------------------------------------------------------------------- fire ---

// Plays once: a flash, a ball of fire, dark smoke that rises, sparks and a wave along the ground
VfxSystemComponent Explosion() {
    VfxSystemComponent s = Named("__preset_impact_explosion__", 1.8f);
    s.looping = false;
    s.autoDestroy = true;

    VfxEmitterConfig& smoke = Sprites(s, "Smoke", VfxBlendMode::Alpha, 3);
    smoke.maxParticles = 64;
    Once(smoke, 0.05f, 26);
    smoke.origin.offset = {0, 0.9f, 0};
    smoke.shape = Shape::Hemisphere;
    smoke.shapeRadius = 0.9f;
    smoke.shapeNormalDir = true;
    smoke.dirSpreadDeg = 30.0f;
    Life(smoke, 1.6f, 3.2f);
    Speed(smoke, 2.0f, 6.0f);
    Size(smoke, 2.4f, 4.2f);
    Spin(smoke, 35);
    Lit(smoke, 0.95f);
    smoke.emissiveBoost = 0.12f; // Glows a little from the fire inside
    smoke.softFadeDistance = 0.9f;
    smoke.colorOverLife = {{0, {0.90f, 0.38f, 0.12f, 0}}, {0.07f, {0.80f, 0.34f, 0.14f, 0.85f}}, {0.22f, {0.24f, 0.19f, 0.18f, 0.9f}}, {0.6f, {0.24f, 0.23f, 0.24f, 0.55f}}, {1, {0.34f, 0.34f, 0.36f, 0}}};
    smoke.sizeOverLife = {{0, 0.3f, kSmooth}, {0.25f, 0.85f, kSmooth}, {1, 1.4f, kSmooth}};
    Slow(smoke, 2.6f);
    smoke.AddForce(Force::Gravity).vector = {0, 2.6f, 0};
    Curl(smoke, 1.4f, 0.4f);

    VfxEmitterConfig& dust = Sprites(s, "Dust", VfxBlendMode::Alpha, 3);
    dust.maxParticles = 48;
    Once(dust, 0.04f, 20);
    dust.origin.offset = {0, 0.25f, 0};
    dust.shape = Shape::Cone;
    dust.shapeRadius = 0.8f;
    dust.coneAngleDeg = 88.0f;
    Life(dust, 0.8f, 1.6f);
    Speed(dust, 7.0f, 13.0f);
    Size(dust, 1.2f, 2.1f);
    Spin(dust, 50);
    Lit(dust, 0.95f);
    dust.softFadeDistance = 0.6f;
    dust.colorOverLife = {{0, {0.62f, 0.52f, 0.42f, 0.5f}}, {0.4f, {0.60f, 0.54f, 0.47f, 0.32f}}, {1, {0.62f, 0.58f, 0.54f, 0}}};
    dust.sizeOverLife = {{0, 0.35f, kSmooth}, {0.4f, 0.95f, kSmooth}, {1, 1.35f, kSmooth}};
    Slow(dust, 4.2f);

    VfxEmitterConfig& fire = Sprites(s, "Fire", VfxBlendMode::Additive, 6);
    fire.maxParticles = 96;
    Once(fire, 0.0f, 40);
    fire.origin.offset = {0, 0.8f, 0};
    fire.shape = Shape::Hemisphere;
    fire.shapeRadius = 0.5f;
    fire.shapeNormalDir = true;
    fire.dirSpreadDeg = 25.0f;
    Life(fire, 0.35f, 0.85f);
    Speed(fire, 3.0f, 12.0f);
    Size(fire, 1.8f, 3.6f);
    Spin(fire, 110);
    fire.emissiveBoost = 2.6f;
    fire.emissiveParamName = "GlowPower";
    fire.colorOverLife = {{0, {1, 0.88f, 0.45f, 1}}, {0.3f, {1, 0.58f, 0.10f, 0.9f}}, {0.7f, {0.90f, 0.27f, 0.04f, 0.6f}}, {1, {0.35f, 0.07f, 0.03f, 0}}};
    fire.sizeOverLife = {{0, 0.35f, kSmooth}, {0.3f, 1, kSmooth}, {1, 0.7f, kSmooth}};
    Slow(fire, 4.6f);
    fire.AddForce(Force::Gravity).vector = {0, 4.0f, 0};

    VfxEmitterConfig& flash = Sprites(s, "Flash", VfxBlendMode::Additive, 0);
    flash.maxParticles = 4;
    Once(flash, 0.0f, 1);
    flash.origin.offset = {0, 1.2f, 0};
    Life(flash, 0.18f, 0.18f);
    Speed(flash, 0, 0);
    Size(flash, 9.0f, 9.0f);
    flash.softFadeDistance = 3.0f;
    flash.emissiveBoost = 7.0f;
    flash.emissiveParamName = "GlowPower";
    flash.colorOverLife = {{0, {1, 0.96f, 0.88f, 1}}, {1, {1, 0.6f, 0.25f, 0}}};
    flash.sizeOverLife = {{0, 0.5f}, {0.3f, 1}, {1, 0.7f}};

    VfxEmitterConfig& wave = Add(s, "Shock Wave", VfxRendererType::Ring, VfxBlendMode::Additive);
    wave.maxParticles = 4;
    Once(wave, 0.02f, 1);
    wave.origin.offset = {0, 0.08f, 0};
    Life(wave, 0.42f, 0.42f);
    Speed(wave, 0, 0);
    Size(wave, 5.4f, 5.4f);
    wave.ringInnerRatio = 0.72f;
    wave.emissiveBoost = 1.5f;
    wave.sizeOverLife = {{0, 0.1f, VfxKeyMode::Free, 0, 3.4f}, {1, 1, VfxKeyMode::Free, 0.3f, 0}};
    wave.colorOverLife = {{0, {1, 0.95f, 0.85f, 0.9f}}, {0.4f, {1, 0.80f, 0.55f, 0.45f}}, {1, {0.9f, 0.5f, 0.25f, 0}}};

    VfxEmitterConfig& sparks = Sprites(s, "Sparks", VfxBlendMode::Additive, 1);
    sparks.velocityAligned = true;
    sparks.stretchFactor = 0.30f;
    sparks.maxParticles = 256;
    Once(sparks, 0.0f, 70);
    sparks.origin.offset = {0, 0.6f, 0};
    sparks.shape = Shape::Hemisphere;
    sparks.shapeRadius = 0.4f;
    sparks.shapeNormalDir = true;
    sparks.dirSpreadDeg = 15.0f;
    Life(sparks, 0.5f, 1.4f);
    Speed(sparks, 8.0f, 21.0f);
    Size(sparks, 0.12f, 0.26f);
    sparks.emissiveBoost = 6.0f;
    sparks.emissiveParamName = "GlowPower";
    sparks.burstScaleParamName = "BurstScale";
    sparks.colorOverLife = {{0, {1, 0.95f, 0.75f, 1}}, {0.4f, {1, 0.6f, 0.18f, 1}}, {1, {1, 0.15f, 0.05f, 0}}};
    sparks.sizeOverLife = {{0, 1}, {0.7f, 0.8f}, {1, 0}};
    Fall(sparks, 22.0f);
    Slow(sparks, 0.7f);
    VfxForce& bounce = sparks.AddForce(Force::Collision);
    bounce.bounce = 0.5f;
    bounce.friction = 0.25f;

    VfxEmitterConfig& chunks = Add(s, "Chunks", VfxRendererType::Mesh, VfxBlendMode::Alpha);
    chunks.meshPath = "__shard__";
    chunks.maxParticles = 32;
    Once(chunks, 0.0f, 9);
    chunks.origin.offset = {0, 0.5f, 0};
    chunks.shape = Shape::Hemisphere;
    chunks.shapeRadius = 0.4f;
    chunks.shapeNormalDir = true;
    chunks.dirSpreadDeg = 20.0f;
    Life(chunks, 1.1f, 1.7f);
    Speed(chunks, 7.0f, 14.0f);
    Size(chunks, 0.22f, 0.44f);
    chunks.rotationMax = glm::vec3(360);
    chunks.angVelMin = glm::vec3(-540);
    chunks.angVelMax = glm::vec3(540);
    Lit(chunks, 0.8f);
    chunks.depthWrite = true;
    chunks.colorOverLife = {{0, {0.32f, 0.22f, 0.17f, 1}}, {1, {0.20f, 0.18f, 0.18f, 1}}};
    chunks.sizeOverLife = {{0, 1}, {0.8f, 1}, {1, 0}};
    Fall(chunks, 22.0f);
    VfxForce& rubble = chunks.AddForce(Force::Collision);
    rubble.bounce = 0.35f;
    rubble.friction = 0.4f;
    chunks.subEmitters.push_back({Trigger::OnInterval, "Chunk Fire", 1, 1.0f, 0.02f, 0.15f});

    VfxEmitterConfig& trail = Sprites(s, "Chunk Fire", VfxBlendMode::Additive, 6);
    trail.maxParticles = 320;
    trail.dirSpreadDeg = 180.0f;
    Life(trail, 0.18f, 0.45f);
    Speed(trail, 0.1f, 0.7f);
    Size(trail, 0.35f, 0.75f);
    Spin(trail, 120);
    trail.emissiveBoost = 2.2f;
    trail.colorOverLife = {{0, {1, 0.72f, 0.22f, 0.8f}}, {0.4f, {1, 0.42f, 0.06f, 0.6f}}, {1, {0.5f, 0.10f, 0.04f, 0}}};
    trail.sizeOverLife = {{0, 1}, {1, 0.3f}};
    return s;
}

VfxSystemComponent Campfire() {
    VfxSystemComponent s = Named("Campfire", 4.0f, 4.0f);

    const auto log = [&](const char* name, const glm::vec3& at, const glm::vec3& turn, float size) {
        VfxEmitterConfig& e = Add(s, name, VfxRendererType::Mesh, VfxBlendMode::Alpha);
        e.meshPath = "__cylinder__";
        e.maxParticles = 4;
        e.bursts = {{0, 1, 0, 4.0f}}; // The next one is there before this one goes
        e.localSpace = true;
        e.origin.offset = at;
        Life(e, 4.05f, 4.05f);
        Speed(e, 0, 0);
        Size(e, size, size);
        e.rotationMin = e.rotationMax = turn;
        Lit(e, 0.9f);
        e.depthWrite = true;
        e.colorOverLife = {{0, {0.30f, 0.17f, 0.10f, 1}}};
        e.sizeOverLife = {{0, 1}};
        e.properties[P::ScaleX] = 5.6f;
    };
    log("Log 1", {0.10f, 0.16f, 0.12f}, {0, 28, 4}, 0.32f);
    log("Log 2", {-0.05f, 0.18f, -0.10f}, {0, -34, -3}, 0.30f);
    log("Log 3", {0.02f, 0.34f, 0.02f}, {0, 92, 7}, 0.27f);

    VfxEmitterConfig& smoke = Sprites(s, "Smoke", VfxBlendMode::Alpha, 3);
    smoke.maxParticles = 48;
    smoke.spawnRate = 5.0f;
    smoke.origin.offset = {0, 2.3f, 0};
    smoke.shape = Shape::Sphere;
    smoke.shapeRadius = 0.3f;
    smoke.dirSpreadDeg = 10.0f;
    Life(smoke, 2.0f, 3.2f);
    Speed(smoke, 1.0f, 1.6f);
    Size(smoke, 1.1f, 1.8f);
    Spin(smoke, 30);
    Lit(smoke, 0.95f);
    smoke.emissiveBoost = 0.05f;
    smoke.colorOverLife = {{0, {0.62f, 0.50f, 0.44f, 0}}, {0.25f, {0.56f, 0.54f, 0.55f, 0.20f}}, {0.6f, {0.62f, 0.62f, 0.64f, 0.12f}}, {1, {0.7f, 0.7f, 0.72f, 0}}};
    smoke.sizeOverLife = {{0, 0.4f, kSmooth}, {1, 1.5f, kSmooth}};
    Curl(smoke, 0.8f, 0.4f);
    VfxForce& breeze = smoke.AddForce(Force::Wind);
    breeze.vector = {0.4f, 1.4f, 0.1f};
    breeze.strength = 0.5f;

    VfxEmitterConfig& glow = Sprites(s, "Glow", VfxBlendMode::SoftAdditive, 0);
    glow.maxParticles = 12;
    glow.spawnRate = 6.0f;
    glow.origin.offset = {0, 1.0f, 0};
    Life(glow, 0.5f, 0.9f);
    Speed(glow, 0, 0);
    Size(glow, 5.0f, 6.4f);
    glow.emissiveBoost = 0.55f;
    glow.colorOverLife = Fade({1, 0.42f, 0.10f}, 0.13f, 0.4f, 0.6f);
    glow.sizeOverLife = {{0, 1}};

    // Every flame stands for a moment, licks upwards and frays
    const auto tongues = [&](const char* name, float rate, float wide, float small, float big, float slow, float fast, float brightness, const std::vector<VfxColorStop>& colors) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Additive, 11);
        e.maxParticles = 64;
        e.spawnRate = rate;
        e.shape = Shape::Cone;
        e.shapeRadius = wide;
        e.coneAngleDeg = 5.0f;
        e.origin.offset = {0, small * 0.65f, 0};
        Life(e, 0.45f, 0.95f);
        Speed(e, slow, fast);
        Size(e, small, big);
        e.rotationMin.z = -9.0f;
        e.rotationMax.z = 9.0f;
        e.softFadeDistance = 0.25f;
        e.emissiveBoost = brightness;
        e.colorOverLife = colors;
        e.sizeOverLife = {{0, 0.65f, kSmooth}, {0.35f, 1, kSmooth}, {1, 0.85f, kSmooth}};
        e.properties[P::ScaleY] = VfxValue::Between(1.25f, 1.8f);
        VfxForce& tip = e.AddForce(Force::Attractor); // Draws the tongues together
        tip.anchor.offset = {0, 3.0f, 0};
        tip.strength = 1.6f;
        tip.radius = 0.0f;
    };
    tongues("Flames", 30.0f, 0.60f, 1.05f, 1.80f, 0.5f, 1.4f, 2.6f, {{0, {1, 0.56f, 0.10f, 0}}, {0.2f, {1, 0.54f, 0.08f, 0.70f}}, {0.55f, {1, 0.43f, 0.04f, 0.6f}}, {1, {0.95f, 0.26f, 0.02f, 0}}});
    tongues("Hot Core", 16.0f, 0.36f, 0.80f, 1.30f, 0.2f, 0.7f, 2.8f, {{0, {1, 0.80f, 0.36f, 0}}, {0.25f, {1, 0.78f, 0.34f, 0.6f}}, {1, {1, 0.42f, 0.08f, 0}}});

    VfxEmitterConfig& bed = Sprites(s, "Embers", VfxBlendMode::Additive, 0); // They lie between the logs and glow
    bed.maxParticles = 48;
    bed.spawnRate = 14.0f;
    bed.shape = Shape::Cone;
    bed.shapeRadius = 0.75f;
    bed.origin.offset = {0, 0.10f, 0};
    Life(bed, 1.2f, 2.4f);
    Speed(bed, 0, 0.02f);
    Size(bed, 0.22f, 0.50f);
    bed.softFadeDistance = 0.1f;
    bed.emissiveBoost = 2.6f;
    bed.colorOverLife = Fade({1, 0.30f, 0.05f}, 0.8f, 0.35f, 0.65f);
    bed.sizeOverLife = {{0, 1}};

    VfxEmitterConfig& sparks = Sprites(s, "Sparks", VfxBlendMode::Additive, 0);
    sparks.maxParticles = 64;
    sparks.spawnRate = 13.0f;
    sparks.shape = Shape::Sphere;
    sparks.shapeRadius = 0.45f;
    sparks.origin.offset = {0, 0.8f, 0};
    sparks.dirSpreadDeg = 25.0f;
    Life(sparks, 0.9f, 2.1f);
    Speed(sparks, 1.4f, 3.2f);
    Size(sparks, 0.06f, 0.13f);
    sparks.emissiveBoost = 6.0f;
    sparks.colorOverLife = {{0, {1, 0.85f, 0.45f, 1}}, {0.5f, {1, 0.45f, 0.10f, 1}}, {1, {0.9f, 0.12f, 0.03f, 0}}};
    sparks.sizeOverLife = {{0, 1}, {0.7f, 0.8f}, {1, 0}};
    Curl(sparks, 6.0f, 0.7f, 0.8f);
    Slow(sparks, 1.0f);
    sparks.AddForce(Force::Gravity).vector = {0, 1.6f, 0};
    return s;
}

VfxSystemComponent Smoke() {
    VfxSystemComponent s = Named("Smoke", 5.0f, 5.0f);
    const auto puffs = [&](const char* name, float rate, float small, float big, float alpha, float shade) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Alpha, 3);
        e.maxParticles = 96;
        e.spawnRate = rate;
        e.shape = Shape::Sphere;
        e.shapeRadius = 0.35f;
        e.origin.offset = {0, 0.3f, 0};
        e.dirSpreadDeg = 9.0f;
        Life(e, 3.2f, 5.0f);
        Speed(e, 1.2f, 1.9f);
        Size(e, small, big);
        Spin(e, 28);
        Lit(e, 0.95f);
        e.softFadeDistance = 0.8f;
        e.colorOverLife = {{0, {glm::vec3(shade), 0}}, {0.08f, {glm::vec3(shade), alpha}}, {0.45f, {glm::vec3(shade + 0.08f), alpha * 0.7f}}, {1, {glm::vec3(shade + 0.18f), 0}}};
        e.sizeOverLife = {{0, 0.35f, kSmooth}, {0.4f, 0.95f, kSmooth}, {1, 1.6f, kSmooth}};
        Curl(e, 0.7f, 0.35f);
        VfxForce& wind = e.AddForce(Force::Wind);
        wind.vector = {0.16f, 1.6f, 0.05f};
        wind.strength = 0.6f;
    };
    puffs("Smoke", 9.0f, 1.8f, 2.7f, 0.80f, 0.48f);
    puffs("Wisps", 6.0f, 0.8f, 1.4f, 0.45f, 0.62f);
    return s;
}

// ------------------------------------------------------------------- parties ---

VfxSystemComponent Fireworks() {
    VfxSystemComponent s = Named("Fireworks", 3.6f);
    const auto rocket = [&](const std::string& color, float time, const glm::vec3& from, const glm::vec3& tilt, const glm::vec3& light, const glm::vec3& deep) {
        VfxEmitterConfig& up = Sprites(s, (color + " Rocket").c_str(), VfxBlendMode::Additive, 0);
        up.maxParticles = 4;
        Once(up, time, 1);
        up.origin.offset = from;
        up.baseDirection = tilt;
        Life(up, 0.95f, 0.95f);
        Speed(up, 11.0f, 11.0f);
        Size(up, 0.45f, 0.45f);
        up.emissiveBoost = 7.0f;
        up.colorOverLife = {{0, {1, 0.92f, 0.75f, 1}}};
        up.sizeOverLife = {{0, 1}, {1, 0.7f}};
        Fall(up, 5.0f);
        up.subEmitters = {{Trigger::OnInterval, "Rocket Tail", 1, 1.0f, 0.012f, 0.05f}, {Trigger::OnDeath, color + " Stars", 150}, {Trigger::OnDeath, "Flash", 1}, {Trigger::OnDeath, "Crackle", 26}};

        VfxEmitterConfig& stars = Sprites(s, (color + " Stars").c_str(), VfxBlendMode::Additive, 1);
        stars.maxParticles = 512;
        stars.velocityAligned = true;
        stars.stretchFactor = 0.55f;
        stars.dirSpreadDeg = 180.0f;
        Life(stars, 1.1f, 1.9f);
        Speed(stars, 6.0f, 11.5f);
        Size(stars, 0.30f, 0.44f);
        stars.emissiveBoost = 6.5f;
        stars.colorOverLife = {{0, {1, 0.98f, 0.92f, 1}}, {0.12f, {light, 1}}, {0.5f, {deep, 1}}, {1, {deep, 0}}};
        stars.sizeOverLife = {{0, 1}, {0.6f, 0.8f}, {1, 0.1f}};
        Slow(stars, 2.3f);
        Fall(stars, 3.2f);
    };
    rocket("Gold", 0.0f, {0, 0.2f, 0}, {0.02f, 1, 0}, {1, 0.80f, 0.35f}, {1, 0.42f, 0.08f});
    rocket("Pink", 0.75f, {-0.8f, 0.2f, 0.3f}, {-0.24f, 1, 0.05f}, {1, 0.45f, 0.75f}, {0.95f, 0.10f, 0.45f});
    rocket("Blue", 1.4f, {0.8f, 0.2f, -0.2f}, {0.24f, 1, -0.05f}, {0.45f, 0.85f, 1}, {0.12f, 0.35f, 1});

    VfxEmitterConfig& tail = Sprites(s, "Rocket Tail", VfxBlendMode::Additive, 0);
    tail.maxParticles = 320;
    tail.dirSpreadDeg = 180.0f;
    Life(tail, 0.25f, 0.7f);
    Speed(tail, 0.1f, 0.6f);
    Size(tail, 0.08f, 0.2f);
    tail.emissiveBoost = 4.5f;
    tail.colorOverLife = {{0, {1, 0.85f, 0.5f, 1}}, {0.4f, {1, 0.5f, 0.15f, 0.8f}}, {1, {0.8f, 0.2f, 0.1f, 0}}};
    tail.sizeOverLife = {{0, 1}, {1, 0.2f}};
    Fall(tail, 2.5f);

    VfxEmitterConfig& flash = Sprites(s, "Flash", VfxBlendMode::Additive, 0);
    flash.maxParticles = 8;
    Life(flash, 0.22f, 0.22f);
    Speed(flash, 0, 0);
    Size(flash, 4.4f, 4.4f);
    flash.emissiveBoost = 1.6f;
    flash.colorOverLife = {{0, {1, 0.92f, 0.75f, 1}}, {0.4f, {1, 0.80f, 0.55f, 0.35f}}, {1, {1, 0.7f, 0.5f, 0}}};
    flash.sizeOverLife = {{0, 0.6f}, {1, 1}};

    VfxEmitterConfig& crackle = Sprites(s, "Crackle", VfxBlendMode::Additive, 4); // Twinkles once the stars are out
    crackle.maxParticles = 160;
    crackle.dirSpreadDeg = 180.0f;
    Life(crackle, 1.1f, 2.0f);
    Speed(crackle, 2.5f, 8.0f);
    Size(crackle, 0.35f, 0.7f);
    crackle.rotationMax.z = 90.0f;
    crackle.emissiveBoost = 5.0f;
    crackle.colorOverLife = {{0, {1, 1, 0.95f, 0}}, {0.45f, {1, 1, 0.95f, 0}}, {0.55f, {1, 1, 0.95f, 1}}, {1, {1, 0.95f, 0.8f, 0}}};
    crackle.sizeOverLife = {{0, 1}, {1, 0.4f}};
    crackle.properties[P::EmissiveMultiplier] = VfxValue::Over({{0, 1}, {0.55f, 1.6f, VfxKeyMode::Step}, {0.62f, 0.1f, VfxKeyMode::Step}, {0.69f, 1.8f, VfxKeyMode::Step}, {0.76f, 0.1f, VfxKeyMode::Step}, {0.83f, 1.5f, VfxKeyMode::Step}, {0.9f, 0.1f, VfxKeyMode::Step}, {0.95f, 1}});
    Slow(crackle, 2.3f);
    Fall(crackle, 3.0f);
    return s;
}

VfxSystemComponent Confetti() {
    VfxSystemComponent s = Named("Confetti", 4.0f);
    const auto paper = [&](const char* name, const glm::vec3& color) {
        VfxEmitterConfig& e = Add(s, name, VfxRendererType::Mesh, VfxBlendMode::Alpha);
        e.meshPath = "__cube__";
        e.maxParticles = 96;
        Once(e, 0.0f, 26);
        e.shape = Shape::Cone;
        e.shapeRadius = 0.25f;
        e.coneAngleDeg = 32.0f;
        Life(e, 2.6f, 4.0f);
        Speed(e, 7.0f, 15.0f);
        Size(e, 0.16f, 0.27f);
        e.rotationMax = glm::vec3(360);
        e.angVelMin = glm::vec3(-420);
        e.angVelMax = glm::vec3(420);
        Lit(e, 0.42f);
        e.emissiveBoost = 0.14f; // Bright in the shade as well
        e.depthWrite = true;
        e.colorOverLife = {{0, {color, 1}}};
        e.sizeOverLife = {{0, 0.3f}, {0.05f, 1}, {0.88f, 1}, {1, 0}};
        e.properties[P::ScaleY] = 0.05f;
        e.properties[P::ScaleX] = VfxValue::Between(0.5f, 1.0f);
        Fall(e, 6.5f);
        Slow(e, 1.7f);
        Curl(e, 5.0f, 0.6f, 0.6f);
        VfxForce& floor = e.AddForce(Force::Collision);
        floor.collision = VfxCollisionMode::Stick;
    };
    paper("Pink", {1.0f, 0.22f, 0.50f});
    paper("Yellow", {1.0f, 0.80f, 0.12f});
    paper("Blue", {0.14f, 0.58f, 1.0f});
    paper("Green", {0.24f, 0.85f, 0.36f});
    paper("Violet", {0.62f, 0.34f, 1.0f});
    return s;
}

VfxSystemComponent CoinPickup() {
    VfxSystemComponent s = Named("CoinPickup", 1.1f);

    VfxEmitterConfig& flash = Sprites(s, "Flash", VfxBlendMode::Additive, 0);
    flash.maxParticles = 4;
    Once(flash, 0.0f, 1);
    Life(flash, 0.24f, 0.24f);
    Speed(flash, 0, 0);
    Size(flash, 3.2f, 3.2f);
    flash.emissiveBoost = 2.4f;
    flash.colorOverLife = {{0, {1, 0.92f, 0.55f, 1}}, {1, {1, 0.7f, 0.2f, 0}}};
    flash.sizeOverLife = {{0, 0.4f}, {0.3f, 1}, {1, 0.7f}};

    VfxEmitterConfig& ring = Sprites(s, "Ring", VfxBlendMode::Additive, 2);
    ring.maxParticles = 4;
    Once(ring, 0.03f, 1);
    Life(ring, 0.42f, 0.42f);
    Speed(ring, 0, 0);
    Size(ring, 3.4f, 3.4f);
    ring.emissiveBoost = 1.3f;
    ring.colorOverLife = {{0, {1, 0.90f, 0.45f, 0.9f}}, {0.5f, {1, 0.75f, 0.25f, 0.45f}}, {1, {1, 0.65f, 0.12f, 0}}};
    ring.sizeOverLife = {{0, 0.15f, VfxKeyMode::Free, 0, 3.2f}, {1, 1, VfxKeyMode::Free, 0.2f, 0}};

    VfxEmitterConfig& stars = Sprites(s, "Stars", VfxBlendMode::Additive, 4);
    stars.maxParticles = 32;
    Once(stars, 0.0f, 9);
    stars.shape = Shape::Sphere;
    stars.shapeRadius = 0.2f;
    stars.shapeNormalDir = true;
    Life(stars, 0.5f, 0.95f);
    Speed(stars, 2.4f, 5.0f);
    Size(stars, 0.8f, 1.4f);
    stars.angVelMin.z = -140.0f;
    stars.angVelMax.z = 140.0f;
    stars.emissiveBoost = 3.4f;
    stars.colorOverLife = {{0, {1, 0.98f, 0.8f, 1}}, {0.5f, {1, 0.84f, 0.30f, 1}}, {1, {1, 0.6f, 0.1f, 0}}};
    stars.sizeOverLife = {{0, 0.3f}, {0.2f, 1}, {1, 0}};
    Slow(stars, 3.5f);
    stars.AddForce(Force::Gravity).vector = {0, 1.5f, 0};

    VfxEmitterConfig& glitter = Sprites(s, "Glitter", VfxBlendMode::Additive, 0);
    glitter.maxParticles = 96;
    Once(glitter, 0.0f, 34);
    glitter.shape = Shape::Cone;
    glitter.shapeRadius = 0.3f;
    glitter.coneAngleDeg = 65.0f;
    Life(glitter, 0.5f, 1.1f);
    Speed(glitter, 2.5f, 6.5f);
    Size(glitter, 0.10f, 0.22f);
    glitter.emissiveBoost = 4.0f;
    glitter.colorOverLife = {{0, {1, 0.95f, 0.65f, 1}}, {0.6f, {1, 0.75f, 0.2f, 1}}, {1, {1, 0.5f, 0.1f, 0}}};
    glitter.sizeOverLife = {{0, 1}, {1, 0.1f}};
    glitter.properties[P::EmissiveMultiplier] = VfxValue::Over(MakeVfxCurve(VfxCurvePreset::Wave, 0.4f, 1.6f));
    Fall(glitter, 9.0f);
    Slow(glitter, 1.6f);
    return s;
}

// --------------------------------------------------------------------- magic ---

VfxSystemComponent MagicCircle() {
    VfxSystemComponent s = Named("MagicCircle", 4.0f, 4.0f);
    const auto circle = [&](const char* name, float size, float turn, float height, const glm::vec3& color, float glow) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Additive, 7);
        e.maxParticles = 4;
        e.bursts = {{0, 1, 0, 2.0f}};
        e.origin.offset = {0, height, 0};
        e.facing = VfxFacing::Fixed;
        e.localSpace = true;
        Life(e, 4.0f, 4.0f);
        Speed(e, 0, 0);
        Size(e, size, size);
        e.emissiveBoost = glow;
        e.colorOverLife = {{0, {color, 0}}, {0.5f, {color, 0.85f}}, {1, {color, 0}}};
        e.sizeOverLife = {{0, 1}};
        e.properties[P::RotationSpeed] = turn;
    };
    circle("Big Circle", 7.0f, 16.0f, 0.05f, {0.42f, 0.36f, 1}, 2.4f);
    circle("Small Circle", 3.6f, -38.0f, 0.42f, {0.40f, 0.80f, 1}, 2.0f);

    VfxEmitterConfig& wall = Add(s, "Light Wall", VfxRendererType::Ring, VfxBlendMode::SoftAdditive);
    wall.maxParticles = 4;
    wall.bursts = {{0, 1, 0, 1.0f}};
    wall.localSpace = true;
    Life(wall, 2.0f, 2.0f);
    Speed(wall, 0, 0);
    Size(wall, 3.1f, 3.1f);
    wall.ringInnerRatio = 1.0f;
    wall.ringHeight = 0.55f;
    wall.uvScroll = {0.04f, -0.35f};
    wall.emissiveBoost = 0.8f;
    wall.colorOverLife = {{0, {0.45f, 0.30f, 1, 0}}, {0.5f, {0.45f, 0.35f, 1, 0.55f}}, {1, {0.35f, 0.55f, 1, 0}}};
    wall.sizeOverLife = {{0, 1}};
    wall.properties[P::ScaleY] = VfxValue::Over({{0, 0.4f, kSmooth}, {1, 1.3f, kSmooth}});

    VfxEmitterConfig& rays = Sprites(s, "Rising Light", VfxBlendMode::Additive, 1);
    rays.maxParticles = 96;
    rays.spawnRate = 26.0f;
    rays.shape = Shape::Torus;
    rays.shapeRadius = 2.7f;
    rays.shapeInnerRadius = 0.35f;
    rays.velocityAligned = true;
    rays.stretchFactor = 1.6f;
    Life(rays, 0.9f, 1.7f);
    Speed(rays, 1.4f, 3.0f);
    Size(rays, 0.12f, 0.24f);
    rays.emissiveBoost = 3.0f;
    rays.colorOverLife = {{0, {0.5f, 0.6f, 1, 0}}, {0.25f, {0.65f, 0.75f, 1, 0.9f}}, {1, {0.6f, 0.3f, 1, 0}}};
    rays.sizeOverLife = {{0, 0.6f}, {0.4f, 1}, {1, 0.4f}};

    VfxEmitterConfig& stars = Sprites(s, "Sparkles", VfxBlendMode::Additive, 4);
    stars.maxParticles = 48;
    stars.spawnRate = 9.0f;
    stars.shape = Shape::Cone;
    stars.shapeRadius = 2.9f;
    stars.coneAngleDeg = 8.0f;
    Life(stars, 1.0f, 2.2f);
    Speed(stars, 0.5f, 1.4f);
    Size(stars, 0.4f, 0.9f);
    stars.emissiveBoost = 2.8f;
    stars.colorOverLife = {{0, {0.8f, 0.85f, 1, 0}}, {0.3f, {0.85f, 0.88f, 1, 1}}, {1, {0.6f, 0.45f, 1, 0}}};
    stars.sizeOverLife = MakeVfxCurve(VfxCurvePreset::Bell, 0.1f, 1.0f);
    stars.AddForce(Force::Orbit).strength = 30.0f;
    return s;
}

// -------------------------------------------------------------------- impact ---

VfxSystemComponent DustPuff() {
    VfxSystemComponent s = Named("DustPuff", 1.2f);
    const auto puffs = [&](const char* name, int count, float angle, float slow, float fast, float small, float big, float alpha) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Alpha, 3);
        e.maxParticles = 64;
        Once(e, 0.0f, count);
        e.shape = Shape::Cone;
        e.shapeRadius = 0.5f;
        e.coneAngleDeg = angle;
        e.origin.offset = {0, 0.2f, 0};
        Life(e, 0.55f, 1.15f);
        Speed(e, slow, fast);
        Size(e, small, big);
        Spin(e, 60);
        Lit(e, 0.95f);
        e.softFadeDistance = 0.5f;
        e.colorOverLife = {{0, {0.80f, 0.72f, 0.60f, alpha}}, {0.4f, {0.82f, 0.76f, 0.66f, alpha * 0.65f}}, {1, {0.88f, 0.84f, 0.78f, 0}}};
        e.sizeOverLife = {{0, 0.35f, kSmooth}, {0.35f, 0.9f, kSmooth}, {1, 1.3f, kSmooth}};
        Slow(e, 4.6f);
    };
    puffs("Dust", 22, 88.0f, 3.5f, 9.0f, 0.9f, 1.6f, 0.75f);
    puffs("Light Dust", 10, 60.0f, 1.5f, 5.0f, 0.6f, 1.1f, 0.45f);

    VfxEmitterConfig& grit = Add(s, "Pebbles", VfxRendererType::Mesh, VfxBlendMode::Alpha);
    grit.meshPath = "__shard__";
    grit.maxParticles = 48;
    Once(grit, 0.0f, 12);
    grit.shape = Shape::Cone;
    grit.shapeRadius = 0.6f;
    grit.coneAngleDeg = 60.0f;
    Life(grit, 0.45f, 0.8f);
    Speed(grit, 2.5f, 5.5f);
    Size(grit, 0.05f, 0.12f);
    grit.rotationMax = glm::vec3(360);
    grit.angVelMin = glm::vec3(-500);
    grit.angVelMax = glm::vec3(500);
    Lit(grit, 0.9f);
    grit.depthWrite = true;
    grit.colorOverLife = {{0, {0.52f, 0.44f, 0.34f, 1}}};
    grit.sizeOverLife = {{0, 1}, {0.8f, 1}, {1, 0}};
    Fall(grit, 16.0f);
    return s;
}

// --------------------------------------------------------------------- water ---

VfxSystemComponent WaterSplash() {
    VfxSystemComponent s = Named("WaterSplash", 1.8f);

    VfxEmitterConfig& rings = Sprites(s, "Ripples", VfxBlendMode::Alpha, 2);
    rings.maxParticles = 8;
    rings.bursts = {{0.0f, 1, 3, 0.22f}};
    rings.origin.offset = {0, 0.06f, 0};
    rings.facing = VfxFacing::Fixed;
    Life(rings, 1.1f, 1.1f);
    Speed(rings, 0, 0);
    Size(rings, 6.0f, 6.0f);
    rings.emissiveBoost = 1.0f;
    rings.colorOverLife = {{0, {0.85f, 0.96f, 1, 0.75f}}, {0.5f, {0.75f, 0.92f, 1, 0.4f}}, {1, {0.7f, 0.9f, 1, 0}}};
    rings.sizeOverLife = {{0, 0.12f, VfxKeyMode::Free, 0, 1.9f}, {1, 1, VfxKeyMode::Free, 0.4f, 0}};

    VfxEmitterConfig& crown = Sprites(s, "Crown", VfxBlendMode::Alpha, 0); // Tongues of water around the edge
    crown.maxParticles = 96;
    Once(crown, 0.0f, 56);
    crown.shape = Shape::Torus;
    crown.shapeRadius = 0.6f;
    crown.shapeInnerRadius = 0.05f;
    crown.shapeNormalDir = true;
    crown.baseDirection = {0, 1, 0};
    crown.velocityAligned = true;
    crown.stretchFactor = 0.16f;
    Life(crown, 0.55f, 0.85f);
    Speed(crown, 4.2f, 6.6f);
    Size(crown, 0.26f, 0.46f);
    Lit(crown, 0.35f);
    crown.emissiveBoost = 0.22f;
    crown.colorOverLife = {{0, {0.72f, 0.92f, 1, 0.9f}}, {0.6f, {0.84f, 0.97f, 1, 0.75f}}, {1, {0.9f, 1, 1, 0}}};
    crown.sizeOverLife = {{0, 0.7f, kSmooth}, {0.3f, 1, kSmooth}, {1, 0.35f, kSmooth}};
    Fall(crown, 14.0f);

    VfxEmitterConfig& foam = Sprites(s, "Foam", VfxBlendMode::Alpha, 3);
    foam.maxParticles = 48;
    Once(foam, 0.0f, 20);
    foam.shape = Shape::Cone;
    foam.shapeRadius = 0.35f;
    foam.coneAngleDeg = 24.0f;
    Life(foam, 0.4f, 0.8f);
    Speed(foam, 2.0f, 6.5f);
    Size(foam, 0.7f, 1.2f);
    Spin(foam, 90);
    Lit(foam, 0.9f);
    foam.emissiveBoost = 0.12f;
    foam.colorOverLife = {{0, {0.86f, 0.96f, 1, 0.85f}}, {0.5f, {0.80f, 0.94f, 1, 0.5f}}, {1, {0.8f, 0.94f, 1, 0}}};
    foam.sizeOverLife = {{0, 0.4f, kSmooth}, {0.4f, 0.9f, kSmooth}, {1, 1.25f, kSmooth}};
    Fall(foam, 15.0f);

    VfxEmitterConfig& drops = Sprites(s, "Drops", VfxBlendMode::Premultiplied, 5);
    drops.maxParticles = 96;
    Once(drops, 0.0f, 30);
    drops.shape = Shape::Cone;
    drops.shapeRadius = 0.4f;
    drops.coneAngleDeg = 38.0f;
    Life(drops, 0.9f, 1.4f);
    Speed(drops, 4.0f, 9.0f);
    Size(drops, 0.10f, 0.22f);
    Lit(drops, 0.03f, 0.1f);
    drops.softFadeDistance = 0.05f;
    drops.colorOverLife = {{0, {0.85f, 0.97f, 1, 1}}, {0.85f, {0.85f, 0.97f, 1, 1}}, {1, {0.9f, 1, 1, 0}}};
    drops.sizeOverLife = {{0, 1}, {1, 0.7f}};
    drops.properties[P::ScaleY] = 1.15f;
    Fall(drops, 15.0f);
    drops.AddForce(Force::Collision).killOnHit = true;

    VfxEmitterConfig& spray = Sprites(s, "Spray", VfxBlendMode::Additive, 1);
    spray.maxParticles = 160;
    Once(spray, 0.0f, 70);
    spray.shape = Shape::Cone;
    spray.shapeRadius = 0.45f;
    spray.coneAngleDeg = 42.0f;
    spray.velocityAligned = true;
    spray.stretchFactor = 0.20f;
    Life(spray, 0.6f, 1.2f);
    Speed(spray, 4.0f, 10.0f);
    Size(spray, 0.10f, 0.20f);
    spray.emissiveBoost = 1.6f;
    spray.colorOverLife = {{0, {0.80f, 0.95f, 1, 0.9f}}, {0.7f, {0.65f, 0.90f, 1, 0.6f}}, {1, {0.6f, 0.88f, 1, 0}}};
    spray.sizeOverLife = {{0, 1}, {1, 0.5f}};
    Fall(spray, 15.0f);
    return s;
}

VfxSystemComponent WaterMotes() {
    VfxSystemComponent s = Named("WaterMotes", 6.0f, 14.0f);
    const auto motes = [&](const char* name, float rate, float small, float big, float alpha, const glm::vec3& color) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Additive, 0);
        e.maxParticles = 256;
        e.spawnRate = rate;
        e.shape = Shape::Box;
        e.shapeBoxExtents = {6, 3, 6};
        e.dirSpreadDeg = 180.0f;
        Life(e, 7.0f, 13.0f);
        Speed(e, 0.02f, 0.10f);
        Size(e, small, big);
        e.emissiveBoost = 1.9f;
        e.softFadeDistance = 0.2f;
        e.colorOverLife = Fade(color, alpha, 0.2f, 0.8f);
        e.sizeOverLife = {{0, 1}};
        e.properties[P::EmissiveMultiplier] = VfxValue::Over(MakeVfxCurve(VfxCurvePreset::Wave, 0.6f, 1.4f));
        Curl(e, 0.10f, 0.4f, 0.05f);
        Slow(e, 0.35f);
        e.AddForce(Force::Gravity).vector = {0, 0.012f, 0};
    };
    motes("Bright Specks", 20.0f, 0.05f, 0.12f, 1.0f, {0.85f, 0.98f, 1});
    motes("Soft Specks", 5.0f, 0.16f, 0.34f, 0.26f, {0.60f, 0.92f, 1});
    return s;
}

// -------------------------------------------------------------------- nature ---

VfxSystemComponent Rain() {
    VfxSystemComponent s = Named("Rain", 4.0f, 1.0f);
    VfxEmitterConfig& drops = Sprites(s, "Raindrops", VfxBlendMode::Alpha, 1);
    drops.maxParticles = 768;
    drops.spawnRate = 900.0f;
    drops.origin.offset = {0, 10, 0};
    drops.shape = Shape::Box;
    drops.shapeBoxExtents = {8, 0.8f, 8};
    drops.baseDirection = {0.07f, -1, 0.02f};
    drops.dirSpreadDeg = 1.0f;
    drops.velocityAligned = true;
    drops.stretchFactor = 0.55f;
    Life(drops, 0.62f, 0.66f);
    Speed(drops, 19.0f, 23.0f);
    Size(drops, 0.10f, 0.17f);
    Lit(drops, 0.95f);
    drops.emissiveBoost = 0.16f;
    drops.colorOverLife = {{0, {0.80f, 0.90f, 1, 0}}, {0.1f, {0.80f, 0.90f, 1, 0.75f}}, {1, {0.80f, 0.90f, 1, 0.75f}}};
    drops.sizeOverLife = {{0, 1}};
    drops.AddForce(Force::Collision).killOnHit = true;
    drops.subEmitters = {{Trigger::OnCollision, "Splashes", 1, 0.7f}, {Trigger::OnCollision, "Spray", 2, 0.5f}};

    VfxEmitterConfig& rings = Sprites(s, "Splashes", VfxBlendMode::Alpha, 2);
    rings.maxParticles = 384;
    rings.facing = VfxFacing::Fixed;
    rings.alignToNormal = true;
    Life(rings, 0.25f, 0.40f);
    Speed(rings, 0, 0);
    Size(rings, 0.35f, 0.65f);
    Lit(rings, 0.95f);
    rings.emissiveBoost = 0.16f;
    rings.colorOverLife = {{0, {0.85f, 0.94f, 1, 0.55f}}, {1, {0.85f, 0.94f, 1, 0}}};
    rings.sizeOverLife = {{0, 0.2f}, {1, 1}};

    VfxEmitterConfig& spray = Sprites(s, "Spray", VfxBlendMode::Alpha, 0);
    spray.maxParticles = 512;
    spray.dirSpreadDeg = 45.0f;
    Life(spray, 0.18f, 0.32f);
    Speed(spray, 1.2f, 2.6f);
    Size(spray, 0.05f, 0.10f);
    Lit(spray, 0.95f);
    spray.emissiveBoost = 0.16f;
    spray.colorOverLife = {{0, {0.88f, 0.95f, 1, 0.8f}}, {1, {0.88f, 0.95f, 1, 0}}};
    spray.sizeOverLife = {{0, 1}};
    Fall(spray, 14.0f);
    return s;
}

VfxSystemComponent Snow() {
    VfxSystemComponent s = Named("Snow", 6.0f, 9.0f);
    const auto flakes = [&](const char* name, float rate, float small, float big, float slow, float fast) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Alpha, 0);
        e.maxParticles = 640;
        e.spawnRate = rate;
        e.origin.offset = {0, 5.2f, 0}; // They appear everywhere, so the air is as full below as above
        e.shape = Shape::Box;
        e.shapeBoxExtents = {9, 5, 9};
        e.baseDirection = {0.1f, -1, 0.05f};
        e.dirSpreadDeg = 12.0f;
        Life(e, 5.0f, 7.0f);
        Speed(e, slow, fast);
        Size(e, small, big);
        Lit(e, 0.95f);
        e.emissiveBoost = 0.25f;
        e.softFadeDistance = 0.1f;
        e.colorOverLife = {{0, {0.94f, 0.97f, 1, 0}}, {0.12f, {0.94f, 0.97f, 1, 1}}, {0.88f, {0.94f, 0.97f, 1, 1}}, {1, {0.94f, 0.97f, 1, 0}}};
        e.sizeOverLife = {{0, 1}};
        Curl(e, 0.9f, 0.25f, 0.15f);
        VfxForce& air = e.AddForce(Force::Wind); // Keeps them from getting faster and faster
        air.vector = {0.25f, -(slow + fast) * 0.7f, 0.1f};
        air.strength = 0.7f;
    };
    flakes("Snowflakes", 95.0f, 0.13f, 0.25f, 1.1f, 1.7f);
    flakes("Big Flakes", 10.0f, 0.28f, 0.42f, 1.3f, 1.9f);
    return s;
}

VfxSystemComponent Fireflies() {
    VfxSystemComponent s = Named("Fireflies", 6.0f, 8.0f);
    VfxEmitterConfig& e = Sprites(s, "Fireflies", VfxBlendMode::Additive, 0);
    e.maxParticles = 96;
    e.spawnRate = 5.0f;
    e.origin.offset = {0, 1.8f, 0};
    e.shape = Shape::Box;
    e.shapeBoxExtents = {6, 1.5f, 6};
    e.dirSpreadDeg = 180.0f;
    Life(e, 5.0f, 8.0f);
    Speed(e, 0.1f, 0.5f);
    Size(e, 0.22f, 0.38f);
    e.emissiveBoost = 7.0f;
    e.colorOverLife = Fade({0.80f, 1, 0.28f}, 1.0f, 0.12f, 0.88f);
    e.sizeOverLife = {{0, 1}};
    // Each one lights up a few times and goes dark in between
    e.properties[P::EmissiveMultiplier] = VfxValue::Over({{0, 0.05f, kSmooth}, {0.12f, 1, kSmooth}, {0.24f, 0.05f, kSmooth}, {0.38f, 1.2f, kSmooth}, {0.52f, 0.05f, kSmooth}, {0.64f, 0.9f, kSmooth}, {0.76f, 0.05f, kSmooth}, {0.88f, 1, kSmooth}, {1, 0, kSmooth}});
    Curl(e, 1.8f, 0.35f, 0.25f);
    Slow(e, 0.9f);

    VfxEmitterConfig& halo = Sprites(s, "Soft Light", VfxBlendMode::Additive, 0);
    halo.maxParticles = 24;
    halo.spawnRate = 1.6f;
    halo.origin.offset = {0, 1.8f, 0};
    halo.shape = Shape::Box;
    halo.shapeBoxExtents = {5, 1.2f, 5};
    Life(halo, 4.0f, 7.0f);
    Speed(halo, 0, 0.1f);
    Size(halo, 3.0f, 5.0f);
    halo.emissiveBoost = 0.6f;
    halo.colorOverLife = Fade({0.72f, 1, 0.35f}, 0.05f, 0.4f, 0.6f);
    halo.sizeOverLife = {{0, 1}};
    return s;
}

VfxSystemComponent DriftingLeaves() {
    VfxSystemComponent s = Named("DriftingLeaves", 6.0f, 12.0f);
    const auto leaves = [&](const char* name, float rate, float small, float big, const glm::vec3& color) {
        VfxEmitterConfig& e = Add(s, name, VfxRendererType::Mesh, VfxBlendMode::Alpha);
        e.meshPath = "__leaf__";
        e.maxParticles = 48;
        e.spawnRate = rate;
        e.shape = Shape::Box;
        e.shapeBoxExtents = {10, 3, 10};
        e.origin.offset = {-3, 4.5f, -1}; // The wind carries them across the middle
        e.dirSpreadDeg = 180.0f;
        Life(e, 7.0f, 11.0f);
        Speed(e, 0.2f, 0.8f);
        Size(e, small, big);
        e.rotationMax = glm::vec3(360);
        e.angVelMin = {-120, -80, -120};
        e.angVelMax = {120, 80, 120};
        Lit(e, 0.24f);
        e.emissiveBoost = 0.10f; // Light that shines through
        e.depthWrite = true;
        e.colorOverLife = {{0, {color, 1}}};
        e.sizeOverLife = {{0, 0, kSmooth}, {0.08f, 1, kSmooth}, {0.92f, 1, kSmooth}, {1, 0, kSmooth}};
        VfxForce& wind = e.AddForce(Force::Wind);
        wind.vector = {1.1f, -0.55f, 0.35f};
        wind.strength = 0.8f;
        wind.frequency = 0.12f;
        Curl(e, 2.2f, 0.28f, 0.2f);
    };
    leaves("Leaves", 3.6f, 0.55f, 0.86f, {0.30f, 0.78f, 0.12f});
    leaves("Young Leaves", 2.2f, 0.42f, 0.64f, {0.62f, 0.92f, 0.16f});
    return s;
}

// --------------------------------------------------------------------- light ---

VfxSystemComponent LightRibbons() {
    VfxSystemComponent s = Named("LightRibbons", 20.0f, 20.0f);
    const auto ribbon = [&](const char* name, float turn, const glm::vec3& tilt, float radius, float waves, float width, const glm::vec3& at, const glm::vec3& color, float alpha) {
        VfxEmitterConfig& e = Add(s, name, VfxRendererType::Ribbon, VfxBlendMode::SoftAdditive);
        e.path = VfxPath::Waves; // Once around in `duration`, so there is no seam
        e.pathRadius = radius;
        e.pathAngle = turn;
        e.pathRise = waves;
        e.pathTilt = tilt;
        e.origin.offset = at;
        Life(e, 11.0f, 11.0f);
        e.ribbonUseCustomAxis = true;
        e.ribbonCustomAxis = {0.55f, 1, 0};
        e.ribbonWidth = width;
        e.ribbonMaxPoints = 256;
        e.ribbonMinSegmentDist = 0.16f;
        e.ribbonUvTile = 0.02f;
        e.uvTile = {1, 0.16f};
        e.uvScroll = {-0.05f, 0};
        e.emissiveBoost = 1.0f;
        e.colorOverLife = {{0, {color, 0}}, {0.3f, {color, alpha}}, {0.6f, {glm::mix(color, glm::vec3(1), 0.3f), alpha}}, {1, {color, 0}}};
        e.sizeOverLife = {{0, 0.15f, kSmooth}, {0.45f, 1, kSmooth}, {1, 0.2f, kSmooth}};
    };
    ribbon("White Ribbon", 18.0f, {6, 0, 4}, 7.0f, 1.1f, 1.3f, {0, 3.0f, 0}, {0.95f, 1, 1}, 0.42f);
    ribbon("Cyan Ribbon", -18.0f, {-8, 25, -5}, 6.6f, 1.5f, 1.9f, {0.2f, 2.7f, -0.4f}, {0.35f, 0.90f, 1}, 0.42f);
    ribbon("Lime Ribbon", 18.0f, {8, 190, 6}, 6.0f, 0.9f, 0.9f, {-0.2f, 3.4f, 0.4f}, {0.70f, 1, 0.35f}, 0.40f);
    return s;
}

VfxSystemComponent BokehLights() {
    VfxSystemComponent s = Named("BokehLights", 8.0f, 13.0f);
    const auto discs = [&](const char* name, float rate, float small, float big, float alpha, const glm::vec3& color) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Additive, 10);
        e.maxParticles = 24;
        e.spawnRate = rate;
        e.shape = Shape::Box;
        e.shapeBoxExtents = {8, 2.3f, 8};
        e.origin.offset = {0, 1.2f, 0}; // None is cut off by the ground
        e.dirSpreadDeg = 90.0f;
        Life(e, 8.0f, 13.0f);
        Speed(e, 0.05f, 0.25f);
        Size(e, small, big);
        e.emissiveBoost = 1.0f;
        e.softFadeDistance = 1.2f;
        e.colorOverLife = {{0, {color, 0}}, {0.3f, {color, alpha}}, {0.55f, {color, alpha * 0.6f}}, {0.75f, {color, alpha}}, {1, {color, 0}}};
        e.sizeOverLife = {{0, 0.9f, kSmooth}, {1, 1.1f, kSmooth}};
        Curl(e, 0.12f, 0.15f, 0.05f);
        Slow(e, 0.7f);
    };
    discs("White Lights", 0.46f, 1.2f, 2.6f, 0.13f, {1, 1, 1});
    discs("Cyan Lights", 0.38f, 1.6f, 3.4f, 0.14f, {0.66f, 0.95f, 1});
    discs("Lime Lights", 0.28f, 1.0f, 2.2f, 0.12f, {0.85f, 1, 0.66f});
    return s;
}

} // namespace velvet::presets
