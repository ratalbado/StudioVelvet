#include "engine/vfx/VfxTypes.hpp"

#include <cctype>

namespace velvet {

namespace {

using Shape = VfxSpawnShape;
using Force = VfxForceType;
using Trigger = VfxSubEmitterTrigger;
using P = VfxProperty;
constexpr VfxKeyMode kSmooth = VfxKeyMode::Smooth;

VfxEmitterConfig& Add(VfxSystemComponent& s, const char* name, VfxRendererType type, VfxBlendMode blend) {
    VfxEmitterConfig& e = s.emitters.emplace_back();
    e.name = name;
    e.rendererType = type;
    e.blendMode = blend;
    e.spawnRate = 0.0f;
    e.dissolveEnabled = false;
    e.dirSpreadDeg = 0.0f;
    return e;
}
VfxEmitterConfig& Sprites(VfxSystemComponent& s, const char* name, VfxBlendMode blend, int shape) {
    VfxEmitterConfig& e = Add(s, name, VfxRendererType::Sprite, blend);
    e.proceduralShape = shape;
    return e;
}
void Life(VfxEmitterConfig& e, float low, float high) { e.lifetimeMin = low; e.lifetimeMax = high; }
void Speed(VfxEmitterConfig& e, float low, float high) { e.speedMin = low; e.speedMax = high; }
void Size(VfxEmitterConfig& e, float low, float high) { e.sizeMin = low; e.sizeMax = high; }
void Once(VfxEmitterConfig& e, float time, int count) { e.bursts.push_back({time, count, 1, 1.0f}); }
void Dissolve(VfxEmitterConfig& e, VfxCurve curve, glm::vec3 edge, float width = 0.14f) {
    e.dissolveEnabled = true;
    e.dissolveOverLife = std::move(curve);
    e.dissolveEdgeColor = edge;
    e.dissolveEdgeWidth = width;
}
void Spin(VfxEmitterConfig& e, float degrees) {
    e.rotationMax.z = 360.0f;
    e.angVelMin.z = -degrees;
    e.angVelMax.z = degrees;
}
void Lit(VfxEmitterConfig& e, float roughness, float iridescence = 0.0f) {
    e.litParticles = true;
    e.roughness = roughness;
    e.iridescence = iridescence;
    e.emissiveBoost = 0.0f;
}

// ----------------------------------------------------------------- Frutiger ---

VfxSystemComponent SoapBubbles() {
    VfxSystemComponent s;
    s.presetPath = "SoapBubbles";
    s.duration = 6.0f;
    s.prewarm = 5.0f;
    const auto bubbles = [&](const char* name, float rate, float small, float big, int count) -> VfxEmitterConfig& {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Premultiplied, 5);
        e.maxParticles = count;
        e.spawnRate = rate;
        e.rateParamName = "Amount";
        e.sizeParamName = "BubbleSize";
        e.colorParamName = "Tint";
        e.shape = Shape::Box;
        e.shapeBoxExtents = {2.4f, 0.25f, 2.4f};
        e.dirSpreadDeg = 35.0f;
        Life(e, 3.5f, 7.0f);
        Speed(e, 0.35f, 0.9f);
        Size(e, small, big);
        Lit(e, 0.02f, 1.0f);
        e.softFadeDistance = 0.12f;
        e.colorOverLife = {{0.0f, {1, 1, 1, 0.0f}}, {0.06f, {1, 1, 1, 1}}, {1.0f, {1, 1, 1, 1}}};
        e.sizeOverLife = {{0.0f, 0.1f, kSmooth}, {0.10f, 1.06f, kSmooth}, {0.16f, 1.0f, kSmooth}, {0.96f, 1.0f, kSmooth}, {1.0f, 1.10f, kSmooth}};
        // Slightly soft walls that wobble
        e.properties[P::ScaleX] = VfxValue::Over({{0, 1.06f, kSmooth}, {0.2f, 0.97f, kSmooth}, {0.4f, 1.03f, kSmooth}, {0.6f, 0.98f, kSmooth}, {0.8f, 1.02f, kSmooth}, {1, 1, kSmooth}});
        e.properties[P::ScaleY] = VfxValue::Over({{0, 0.95f, kSmooth}, {0.2f, 1.03f, kSmooth}, {0.4f, 0.97f, kSmooth}, {0.6f, 1.02f, kSmooth}, {0.8f, 0.98f, kSmooth}, {1, 1, kSmooth}});
        VfxForce& lift = e.AddForce(Force::Gravity);
        lift.vector = {0, 0.22f, 0};
        VfxForce& drift = e.AddForce(Force::CurlNoise);
        drift.strength = 1.1f;
        drift.frequency = 0.28f;
        drift.scrollSpeed = 0.12f;
        VfxForce& wind = e.AddForce(Force::Wind);
        wind.vector = {0.5f, 0, 0};
        wind.strength = 0.25f;
        e.AddForce(Force::Drag).strength = 0.35f;
        e.subEmitters.push_back({Trigger::OnDeath, "PopDroplets", 9, 1.0f, 0.05f, 0.3f});
        e.subEmitters.push_back({Trigger::OnDeath, "PopRing", 1});
        return e;
    };
    bubbles("Bubbles", 5.0f, 0.45f, 1.05f, 96);
    bubbles("SmallBubbles", 9.0f, 0.14f, 0.36f, 128);

    VfxEmitterConfig& drops = Sprites(s, "PopDroplets", VfxBlendMode::Additive, 0);
    drops.shape = Shape::Sphere;
    drops.shapeRadius = 0.22f;
    drops.shapeShell = drops.shapeNormalDir = true;
    drops.dirSpreadDeg = 20.0f;
    Life(drops, 0.25f, 0.55f);
    Speed(drops, 0.5f, 1.4f);
    Size(drops, 0.04f, 0.09f);
    drops.emissiveBoost = 1.6f;
    drops.colorOverLife = {{0, {1, 1, 1, 0.9f}}, {0.5f, {0.65f, 0.92f, 1, 0.7f}}, {1, {0.9f, 0.7f, 1, 0}}};
    drops.sizeOverLife = {{0, 1}, {1, 0.2f}};
    drops.AddForce(Force::Gravity).vector = {0, -2.6f, 0};
    drops.AddForce(Force::Drag).strength = 2.5f;

    VfxEmitterConfig& ring = Sprites(s, "PopRing", VfxBlendMode::Additive, 2);
    Life(ring, 0.22f, 0.3f);
    Speed(ring, 0, 0);
    Size(ring, 0.6f, 0.85f);
    ring.emissiveBoost = 0.6f;
    ring.sizeOverLife = {{0, 0.65f}, {1, 1.35f}};
    ring.colorOverLife = {{0, {0.9f, 0.97f, 1, 0.5f}}, {1, {0.75f, 0.85f, 1, 0}}};
    return s;
}

VfxSystemComponent AquaSparkles() {
    VfxSystemComponent s;
    s.presetPath = "AquaSparkles";
    s.prewarm = 2.0f;
    VfxEmitterConfig& stars = Sprites(s, "Stars", VfxBlendMode::Additive, 4);
    stars.maxParticles = 160;
    stars.spawnRate = 34.0f;
    stars.rateParamName = "Amount";
    stars.colorParamName = "Tint";
    stars.shape = Shape::Sphere;
    stars.shapeRadius = 1.9f;
    stars.dirSpreadDeg = 60.0f;
    Life(stars, 0.7f, 1.5f);
    Speed(stars, 0.1f, 0.4f);
    Size(stars, 0.35f, 1.05f);
    stars.rotationMin.z = -12.0f;
    stars.rotationMax.z = 12.0f;
    stars.angVelMin.z = -25.0f;
    stars.angVelMax.z = 25.0f;
    stars.emissiveBoost = 2.6f;
    stars.colorOverLife = {{0, {0.75f, 1, 1, 0}}, {0.25f, {0.85f, 1, 1, 1}}, {0.6f, {0.35f, 0.92f, 1, 1}}, {1, {0.15f, 0.55f, 1, 0}}};
    stars.sizeOverLife = MakeVfxCurve(VfxCurvePreset::Bell, 0.1f, 1.0f);
    stars.properties[P::EmissiveMultiplier] = VfxValue::Over(MakeVfxCurve(VfxCurvePreset::Wave, 0.45f, 1.7f));
    stars.AddForce(Force::CurlNoise).strength = 0.6f;

    VfxEmitterConfig& motes = Sprites(s, "Motes", VfxBlendMode::Additive, 0);
    motes.maxParticles = 160;
    motes.spawnRate = 40.0f;
    motes.rateParamName = "Amount";
    motes.colorParamName = "Tint";
    motes.shape = Shape::Sphere;
    motes.shapeRadius = 2.1f;
    Life(motes, 1.2f, 2.4f);
    Speed(motes, 0.15f, 0.5f);
    motes.dirSpreadDeg = 40.0f;
    Size(motes, 0.05f, 0.13f);
    motes.emissiveBoost = 2.2f;
    motes.colorOverLife = {{0, {0.6f, 1, 0.95f, 0}}, {0.3f, {0.55f, 1, 0.95f, 0.9f}}, {1, {0.2f, 0.7f, 1, 0}}};
    motes.sizeOverLife = MakeVfxCurve(VfxCurvePreset::Bell, 0.3f, 1.0f);
    VfxForce& swirl = motes.AddForce(Force::CurlNoise);
    swirl.strength = 1.4f;
    swirl.frequency = 0.6f;
    motes.AddForce(Force::Drag).strength = 0.8f;

    VfxEmitterConfig& glow = Sprites(s, "Glow", VfxBlendMode::SoftAdditive, 0);
    glow.maxParticles = 12;
    glow.spawnRate = 2.5f;
    glow.colorParamName = "Tint";
    glow.shape = Shape::Sphere;
    glow.shapeRadius = 0.9f;
    Life(glow, 1.8f, 2.8f);
    Speed(glow, 0, 0.15f);
    Size(glow, 1.8f, 3.2f);
    glow.emissiveBoost = 0.5f;
    glow.colorOverLife = {{0, {0.2f, 0.85f, 1, 0}}, {0.5f, {0.2f, 0.85f, 1, 0.22f}}, {1, {0.1f, 0.5f, 1, 0}}};
    glow.sizeOverLife = {{0, 0.8f}, {1, 1.1f}};
    return s;
}

VfxSystemComponent UnderwaterBubbles() {
    VfxSystemComponent s;
    s.presetPath = "UnderwaterBubbles";
    s.duration = 4.0f;
    s.prewarm = 5.0f;
    const auto stream = [&](const char* name, glm::vec3 at, float rate, float size) {
        VfxEmitterConfig& e = Sprites(s, name, VfxBlendMode::Premultiplied, 5);
        e.origin.offset = at;
        e.maxParticles = 128;
        e.spawnRate = rate;
        e.rateParamName = "Amount";
        e.shape = Shape::Cone;
        e.shapeRadius = 0.12f;
        e.coneAngleDeg = 9.0f;
        Life(e, 2.6f, 4.2f);
        Speed(e, 1.0f, 1.7f);
        Size(e, size * 0.45f, size);
        Lit(e, 0.04f, 0.18f);
        e.softFadeDistance = 0.1f;
        e.colorOverLife = {{0, {0.80f, 0.95f, 1, 0}}, {0.05f, {0.80f, 0.95f, 1, 1}}, {0.92f, {0.88f, 0.98f, 1, 1}}, {1, {1, 1, 1, 0}}};
        e.sizeOverLife = {{0, 0.35f, kSmooth}, {0.25f, 0.75f, kSmooth}, {1, 1.15f, kSmooth}}; // Less water above them
        e.properties[P::ScaleX] = VfxValue::Between(1.0f, 1.16f); // Flattened by the water
        e.properties[P::ScaleY] = VfxValue::Between(0.82f, 1.0f);
        e.AddForce(Force::Gravity).vector = {0, 0.75f, 0};
        VfxForce& wobble = e.AddForce(Force::CurlNoise);
        wobble.strength = 3.2f;
        wobble.frequency = 0.9f;
        wobble.scrollSpeed = 0.5f;
        e.AddForce(Force::Drag).strength = 0.7f;
    };
    stream("StreamA", {0, 0, 0}, 11.0f, 0.34f);
    stream("StreamB", {1.3f, 0, 0.5f}, 7.0f, 0.24f);
    stream("StreamC", {-1.1f, 0, -0.7f}, 8.0f, 0.28f);

    VfxEmitterConfig& fizz = Sprites(s, "Fizz", VfxBlendMode::Additive, 5);
    fizz.maxParticles = 420;
    fizz.spawnRate = 90.0f;
    fizz.rateParamName = "Amount";
    fizz.shape = Shape::Box;
    fizz.shapeBoxExtents = {1.6f, 0.05f, 1.0f};
    Life(fizz, 2.0f, 4.0f);
    Speed(fizz, 0.8f, 1.5f);
    fizz.dirSpreadDeg = 14.0f;
    Size(fizz, 0.025f, 0.075f);
    fizz.emissiveBoost = 1.1f;
    fizz.colorOverLife = {{0, {0.7f, 0.95f, 1, 0}}, {0.15f, {0.75f, 0.96f, 1, 0.85f}}, {1, {0.6f, 0.9f, 1, 0}}};
    fizz.sizeOverLife = {{0, 0.6f}, {1, 1}};
    VfxForce& curl = fizz.AddForce(Force::CurlNoise);
    curl.strength = 2.4f;
    curl.frequency = 0.8f;
    fizz.AddForce(Force::Drag).strength = 0.6f;
    return s;
}

// -------------------------------------------------------------------- Combat ---

VfxSystemComponent AnimeFireball() {
    VfxSystemComponent s;
    s.presetPath = "AnimeFireball";
    s.duration = 3.4f;

    VfxEmitterConfig& ball = Sprites(s, "Fireball", VfxBlendMode::Additive, 6);
    ball.maxParticles = 4;
    Once(ball, 0.0f, 1);
    ball.baseDirection = {0, -0.12f, -1};
    ball.origin.offset = {0, 1.6f, 0};
    Life(ball, 0.75f, 0.75f);
    Speed(ball, 13, 13);
    Size(ball, 1.5f, 1.5f);
    Spin(ball, 200);
    ball.emissiveBoost = 5.0f;
    ball.colorOverLife = {{0, {1, 0.80f, 0.26f, 1}}, {1, {1, 0.68f, 0.14f, 1}}};
    ball.sizeOverLife = {{0, 0.3f}, {0.15f, 1}, {1, 1.1f}};
    ball.AddForce(Force::Collision).killOnHit = true;
    ball.subEmitters = {
        {Trigger::OnInterval, "FireTrail", 2, 1.0f, 0.012f, 0.12f}, {Trigger::OnInterval, "TrailEmbers", 1, 1.0f, 0.02f, 0.25f},
        {Trigger::OnDeath, "Flash", 1}, {Trigger::OnDeath, "Fire", 26}, {Trigger::OnDeath, "Sparks", 46},
        {Trigger::OnDeath, "Shockwave", 1}, {Trigger::OnDeath, "Smoke", 18}, {Trigger::OnDeath, "Debris", 10}};

    VfxEmitterConfig& trail = Sprites(s, "FireTrail", VfxBlendMode::Additive, 6);
    trail.shape = Shape::Sphere;
    trail.shapeRadius = 0.18f;
    trail.dirSpreadDeg = 180.0f;
    trail.maxParticles = 256;
    Life(trail, 0.22f, 0.48f);
    Speed(trail, 0.2f, 0.9f);
    Size(trail, 0.6f, 1.15f);
    Spin(trail, 160);
    trail.emissiveBoost = 2.6f;
    trail.colorOverLife = {{0, {1, 0.78f, 0.22f, 0.85f}}, {0.45f, {1, 0.50f, 0.06f, 0.7f}}, {1, {0.60f, 0.14f, 0.05f, 0}}};
    trail.sizeOverLife = {{0, 1}, {1, 0.35f}};
    trail.AddForce(Force::Gravity).vector = {0, 2.5f, 0};

    VfxEmitterConfig& embers = Sprites(s, "TrailEmbers", VfxBlendMode::Additive, 0);
    embers.maxParticles = 128;
    embers.dirSpreadDeg = 180.0f;
    Life(embers, 0.4f, 1.0f);
    Speed(embers, 0.5f, 2.2f);
    Size(embers, 0.05f, 0.13f);
    embers.emissiveBoost = 5.0f;
    embers.colorOverLife = {{0, {1, 0.8f, 0.4f, 1}}, {0.6f, {1, 0.4f, 0.1f, 1}}, {1, {0.8f, 0.1f, 0.05f, 0}}};
    embers.AddForce(Force::CurlNoise).strength = 7.0f;
    embers.AddForce(Force::Drag).strength = 1.2f;

    VfxEmitterConfig& flash = Sprites(s, "Flash", VfxBlendMode::Additive, 0);
    flash.maxParticles = 4;
    Life(flash, 0.20f, 0.20f);
    Speed(flash, 0, 0);
    Size(flash, 7.5f, 7.5f);
    flash.emissiveBoost = 7.0f;
    flash.colorOverLife = {{0, {1, 0.92f, 0.75f, 1}}, {1, {1, 0.5f, 0.2f, 0}}};
    flash.sizeOverLife = {{0, 0.5f}, {0.3f, 1}, {1, 0.7f}};

    VfxEmitterConfig& smoke = Sprites(s, "Smoke", VfxBlendMode::Alpha, 3);
    smoke.maxParticles = 48;
    smoke.shape = Shape::Hemisphere;
    smoke.shapeRadius = 0.7f;
    smoke.shapeNormalDir = true;
    smoke.dirSpreadDeg = 25.0f;
    Life(smoke, 1.5f, 2.8f);
    Speed(smoke, 1.8f, 4.2f);
    Size(smoke, 2.0f, 3.4f);
    Spin(smoke, 35);
    Lit(smoke, 0.95f);
    smoke.emissiveBoost = 0.10f; // Glows a little from the fire inside
    smoke.softFadeDistance = 0.9f;
    smoke.colorOverLife = {{0, {0.95f, 0.45f, 0.18f, 0.0f}}, {0.08f, {0.95f, 0.55f, 0.35f, 0.9f}}, {0.3f, {0.62f, 0.56f, 0.58f, 0.85f}}, {0.7f, {0.66f, 0.65f, 0.70f, 0.45f}}, {1, {0.7f, 0.7f, 0.76f, 0}}};
    smoke.sizeOverLife = {{0, 0.35f, kSmooth}, {0.25f, 0.8f, kSmooth}, {1, 1.35f, kSmooth}};
    smoke.AddForce(Force::Drag).strength = 2.4f;
    smoke.AddForce(Force::Gravity).vector = {0, 1.1f, 0};
    smoke.AddForce(Force::CurlNoise).strength = 1.2f;

    VfxEmitterConfig& fire = Sprites(s, "Fire", VfxBlendMode::Additive, 6);
    fire.maxParticles = 96;
    fire.shape = Shape::Hemisphere;
    fire.shapeRadius = 0.4f;
    fire.shapeNormalDir = true;
    fire.dirSpreadDeg = 30.0f;
    Life(fire, 0.35f, 0.75f);
    Speed(fire, 2.5f, 7.5f);
    Size(fire, 1.3f, 2.7f);
    Spin(fire, 120);
    fire.emissiveBoost = 2.6f;
    fire.colorOverLife = {{0, {1, 0.90f, 0.42f, 1}}, {0.35f, {1, 0.62f, 0.10f, 0.9f}}, {0.75f, {0.90f, 0.30f, 0.04f, 0.6f}}, {1, {0.35f, 0.07f, 0.03f, 0}}};
    fire.sizeOverLife = {{0, 0.35f, kSmooth}, {0.3f, 1, kSmooth}, {1, 0.75f, kSmooth}};
    fire.AddForce(Force::Drag).strength = 4.5f;
    fire.AddForce(Force::Gravity).vector = {0, 3.0f, 0};

    VfxEmitterConfig& wave = Add(s, "Shockwave", VfxRendererType::Ring, VfxBlendMode::Additive);
    wave.maxParticles = 4;
    Life(wave, 0.5f, 0.5f);
    Speed(wave, 0, 0);
    Size(wave, 5.2f, 5.2f);
    wave.alignToNormal = true;
    wave.ringInnerRatio = 0.55f;
    wave.emissiveBoost = 3.0f;
    wave.uvScroll = {0.1f, -1.2f};
    wave.sizeOverLife = {{0, 0.1f, VfxKeyMode::Free, 0, 3.4f}, {1, 1, VfxKeyMode::Free, 0.2f, 0}};
    wave.colorOverLife = {{0, {1, 0.92f, 0.6f, 1}}, {0.4f, {1, 0.65f, 0.16f, 0.8f}}, {1, {0.8f, 0.25f, 0.06f, 0}}};
    Dissolve(wave, {{0, 0}, {0.5f, 0.15f}, {1, 0.9f}}, {1, 0.75f, 0.35f});

    VfxEmitterConfig& debris = Add(s, "Debris", VfxRendererType::Mesh, VfxBlendMode::Alpha);
    debris.meshPath = "__shard__";
    debris.maxParticles = 40;
    debris.shape = Shape::Hemisphere;
    debris.shapeRadius = 0.3f;
    debris.shapeNormalDir = true;
    debris.dirSpreadDeg = 25.0f;
    Life(debris, 1.1f, 1.9f);
    Speed(debris, 4.5f, 10.0f);
    Size(debris, 0.10f, 0.26f);
    debris.rotationMax = glm::vec3(360);
    debris.angVelMin = glm::vec3(-540);
    debris.angVelMax = glm::vec3(540);
    Lit(debris, 0.8f);
    debris.depthWrite = true;
    debris.colorOverLife = {{0, {0.30f, 0.24f, 0.22f, 1}}, {1, {0.25f, 0.22f, 0.22f, 1}}};
    debris.sizeOverLife = {{0, 1}, {0.8f, 1}, {1, 0}};
    debris.AddForce(Force::Gravity).vector = {0, -26, 0};
    VfxForce& rubble = debris.AddForce(Force::Collision);
    rubble.bounce = 0.4f;
    rubble.friction = 0.35f;

    VfxEmitterConfig& sparks = Sprites(s, "Sparks", VfxBlendMode::Additive, 1);
    sparks.velocityAligned = true;
    sparks.stretchFactor = 0.32f;
    sparks.maxParticles = 256;
    sparks.shape = Shape::Hemisphere;
    sparks.shapeRadius = 0.3f;
    sparks.shapeNormalDir = true;
    sparks.dirSpreadDeg = 15.0f;
    Life(sparks, 0.6f, 1.5f);
    Speed(sparks, 6.0f, 16.0f);
    Size(sparks, 0.12f, 0.24f);
    sparks.emissiveBoost = 6.0f;
    sparks.colorOverLife = {{0, {1, 0.95f, 0.75f, 1}}, {0.4f, {1, 0.6f, 0.18f, 1}}, {1, {1, 0.15f, 0.05f, 0}}};
    sparks.sizeOverLife = {{0, 1}, {0.7f, 0.8f}, {1, 0}};
    sparks.AddForce(Force::Gravity).vector = {0, -20, 0};
    sparks.AddForce(Force::Drag).strength = 0.5f;
    VfxForce& bounce = sparks.AddForce(Force::Collision);
    bounce.bounce = 0.6f;
    bounce.friction = 0.2f;
    sparks.subEmitters.push_back({Trigger::OnCollision, "SparkHit", 1, 0.5f});

    VfxEmitterConfig& hit = Sprites(s, "SparkHit", VfxBlendMode::Additive, 4);
    hit.maxParticles = 128;
    Life(hit, 0.10f, 0.18f);
    Speed(hit, 0, 0);
    Size(hit, 0.35f, 0.6f);
    hit.emissiveBoost = 4.0f;
    hit.colorOverLife = {{0, {1, 0.85f, 0.5f, 1}}, {1, {1, 0.4f, 0.1f, 0}}};
    return s;
}

VfxSystemComponent ChainLightning() {
    VfxSystemComponent s;
    s.presetPath = "ChainLightning";
    s.duration = 2.0f;
    const auto beam = [&](const char* name, float width, float noise, int strands, int branches, float glow) -> VfxEmitterConfig& {
        VfxEmitterConfig& e = Add(s, name, VfxRendererType::Beam, VfxBlendMode::Additive);
        e.maxParticles = 8;
        e.ribbonWidth = width;
        e.beamNoise = noise;
        e.strands = strands;
        e.beamBranches = branches;
        e.emissiveBoost = glow;
        e.colorParamName = "Color";
        e.sizeOverLife = {{0, 1}};
        e.colorOverLife = {{0, {0.42f, 0.75f, 1, 1}}};
        return e;
    };
    beam("MainBolt", 0.55f, 0.55f, 1, 5, 3.4f).beamSegments = 48;
    VfxEmitterConfig& thin = beam("Tendrils", 0.20f, 0.95f, 3, 0, 1.8f);
    thin.beamFlicker = 26.0f;
    thin.colorOverLife = {{0, {0.55f, 0.45f, 1, 0.8f}}};
    VfxEmitterConfig& core = beam("Glow", 2.6f, 0.15f, 1, 0, 0.55f);
    core.blendMode = VfxBlendMode::SoftAdditive;
    core.beamJagged = 0.0f;
    core.beamFlicker = 12.0f;
    core.colorOverLife = {{0, {0.15f, 0.35f, 1, 0.35f}}};

    for (const bool end : {false, true}) {
        const VfxAnchor at = end ? VfxEmitterConfig{}.beamEnd : VfxAnchor{};
        VfxEmitterConfig& flare = Sprites(s, end ? "EndFlare" : "StartFlare", VfxBlendMode::Additive, 4);
        flare.origin = at;
        flare.maxParticles = 16;
        flare.spawnRate = 22.0f;
        flare.colorParamName = "Color";
        Life(flare, 0.08f, 0.16f);
        Speed(flare, 0, 0);
        Size(flare, end ? 1.5f : 1.0f, end ? 2.6f : 1.7f);
        flare.rotationMax.z = 360.0f;
        flare.emissiveBoost = 2.6f;
        flare.colorOverLife = {{0, {0.6f, 0.85f, 1, 1}}, {1, {0.4f, 0.4f, 1, 0}}};
        flare.sizeOverLife = {{0, 0.7f}, {0.4f, 1}, {1, 0.6f}};
    }
    VfxEmitterConfig& sparks = Sprites(s, "EndSparks", VfxBlendMode::Additive, 1);
    sparks.origin = VfxEmitterConfig{}.beamEnd;
    sparks.maxParticles = 128;
    sparks.spawnRate = 70.0f;
    sparks.colorParamName = "Color";
    sparks.dirSpreadDeg = 100.0f;
    sparks.velocityAligned = true;
    sparks.stretchFactor = 0.35f;
    Life(sparks, 0.25f, 0.7f);
    Speed(sparks, 3, 9);
    Size(sparks, 0.10f, 0.20f);
    sparks.emissiveBoost = 5.0f;
    sparks.colorOverLife = {{0, {0.9f, 0.97f, 1, 1}}, {0.5f, {0.4f, 0.75f, 1, 1}}, {1, {0.45f, 0.3f, 1, 0}}};
    sparks.AddForce(Force::Gravity).vector = {0, -14, 0};
    sparks.AddForce(Force::Collision);
    return s;
}

VfxSystemComponent SwordSlash() {
    VfxSystemComponent s;
    s.presetPath = "SwordSlash";
    s.duration = 1.3f;
    const auto blade = [&](const char* name, float radius, float width, float life) -> VfxEmitterConfig& {
        VfxEmitterConfig& e = Add(s, name, VfxRendererType::Ribbon, VfxBlendMode::Additive);
        e.path = VfxPath::Swing;
        e.pathRadius = radius;
        e.pathAngle = 230.0f;
        e.pathTime = 0.20f;
        e.pathTilt = {8, 0, -24};
        Life(e, life, life);
        e.ribbonUseCustomAxis = true;
        e.ribbonCustomAxis = {1, 0, 0}; // Along the blade
        e.ribbonWidth = width;
        e.ribbonMaxPoints = 128;
        e.ribbonUvTile = 0.22f;
        e.ribbonTaper = 0.5f;
        e.colorParamName = "SlashColor";
        e.emissiveParamName = "GlowPower";
        return e;
    };
    VfxEmitterConfig& body = blade("Slash", 2.05f, 1.7f, 0.42f);
    body.emissiveBoost = 2.2f;
    body.uvScroll = {-1.4f, 0};
    body.sizeOverLife = {{0, 1}, {0.5f, 0.92f}, {1, 0.55f}};
    body.colorOverLife = {{0, {1, 0.42f, 0.42f, 1}}, {0.2f, {1, 0.10f, 0.14f, 0.95f}}, {1, {0.55f, 0.01f, 0.18f, 0}}};
    Dissolve(body, {{0, 0.0f}, {0.4f, 0.28f}, {1, 1}}, {1, 0.40f, 0.30f}, 0.10f);
    VfxEmitterConfig& edge = blade("Edge", 2.84f, 0.24f, 0.30f);
    edge.emissiveBoost = 6.0f;
    edge.colorOverLife = {{0, {1, 0.96f, 0.94f, 1}}, {0.5f, {1, 0.45f, 0.45f, 1}}, {1, {1, 0.1f, 0.25f, 0}}};
    edge.sizeOverLife = {{0, 1}, {1, 0.1f}};
    VfxEmitterConfig& shade = blade("Shade", 1.85f, 2.0f, 0.5f); // Dark core that makes the red glow stand out
    shade.blendMode = VfxBlendMode::Alpha;
    shade.emissiveBoost = 1.0f;
    shade.emissiveParamName.clear();
    shade.colorParamName.clear();
    shade.colorOverLife = {{0, {0.10f, 0.0f, 0.03f, 0.7f}}, {1, {0.08f, 0.0f, 0.05f, 0}}};
    std::swap(s.emitters[0], s.emitters[2]);

    VfxEmitterConfig& embers = Sprites(s, "Embers", VfxBlendMode::Additive, 0);
    embers.path = VfxPath::Swing;
    embers.pathRadius = 2.6f;
    embers.pathAngle = 230.0f;
    embers.pathTime = 0.20f;
    embers.pathTilt = {8, 0, -24};
    embers.spawnRate = 420.0f;
    embers.maxParticles = 160;
    embers.baseDirection = {0.3f, 0.15f, -1}; // Thrown along the swing
    embers.dirSpreadDeg = 28.0f;
    Life(embers, 0.45f, 1.1f);
    Speed(embers, 1.5f, 6.0f);
    Size(embers, 0.06f, 0.20f);
    embers.emissiveBoost = 4.0f;
    embers.colorParamName = "SlashColor";
    embers.colorOverLife = {{0, {1, 0.60f, 0.50f, 1}}, {0.35f, {1, 0.15f, 0.15f, 1}}, {1, {0.7f, 0.05f, 0.3f, 0}}};
    embers.sizeOverLife = {{0, 1}, {0.7f, 0.7f}, {1, 0}};
    VfxForce& curl = embers.AddForce(Force::CurlNoise);
    curl.strength = 9.0f;
    curl.frequency = 0.7f;
    embers.AddForce(Force::Drag).strength = 2.6f;

    VfxEmitterConfig& sparks = Sprites(s, "Sparks", VfxBlendMode::Additive, 1);
    sparks.path = VfxPath::Swing;
    sparks.pathRadius = 2.9f;
    sparks.pathAngle = 230.0f;
    sparks.pathTime = 0.20f;
    sparks.pathTilt = {8, 0, -24};
    sparks.spawnRate = 190.0f;
    sparks.maxParticles = 64;
    sparks.baseDirection = {0.15f, 0.1f, -1};
    sparks.dirSpreadDeg = 12.0f;
    sparks.velocityAligned = true;
    sparks.stretchFactor = 0.30f;
    Life(sparks, 0.2f, 0.45f);
    Speed(sparks, 7, 15);
    Size(sparks, 0.10f, 0.20f);
    sparks.emissiveBoost = 6.0f;
    sparks.colorParamName = "SlashColor";
    sparks.colorOverLife = {{0, {1, 0.95f, 0.9f, 1}}, {1, {1, 0.2f, 0.25f, 0}}};
    sparks.AddForce(Force::Drag).strength = 3.0f;
    return s;
}

// --------------------------------------------------------------------- Magic ---

VfxSystemComponent HealingAura() {
    VfxSystemComponent s;
    s.presetPath = "HealingAura";
    s.duration = 4.0f;
    s.prewarm = 2.0f;
    const auto tint = [](VfxEmitterConfig& e) { e.colorParamName = "Tint"; };

    VfxEmitterConfig& circle = Sprites(s, "MagicCircle", VfxBlendMode::Additive, 7);
    circle.maxParticles = 4;
    circle.bursts = {{0, 1, 0, 2.0f}};
    circle.origin.offset = {0, 0.05f, 0};
    circle.facing = VfxFacing::Fixed;
    circle.localSpace = true;
    Life(circle, 3.0f, 3.0f);
    Speed(circle, 0, 0);
    Size(circle, 5.0f, 5.0f);
    tint(circle);
    circle.emissiveBoost = 2.2f;
    circle.colorOverLife = {{0, {0.45f, 1, 0.55f, 0}}, {0.33f, {0.5f, 1, 0.55f, 0.9f}}, {0.66f, {0.55f, 1, 0.5f, 0.9f}}, {1, {0.45f, 1, 0.55f, 0}}};
    circle.sizeOverLife = {{0, 0.94f, kSmooth}, {0.33f, 1, kSmooth}, {1, 1, kSmooth}};
    circle.properties[P::RotationSpeed] = 24.0f;

    VfxEmitterConfig& wall = Add(s, "LightWall", VfxRendererType::Ring, VfxBlendMode::SoftAdditive);
    wall.maxParticles = 4;
    wall.bursts = {{0, 1, 0, 0.8f}};
    wall.localSpace = true;
    Life(wall, 1.6f, 1.6f);
    Speed(wall, 0, 0);
    Size(wall, 2.25f, 2.25f);
    tint(wall);
    wall.ringInnerRatio = 1.04f;
    wall.ringHeight = 0.75f;
    wall.uvScroll = {0.05f, -0.5f};
    wall.emissiveBoost = 0.9f;
    wall.colorOverLife = {{0, {0.4f, 1, 0.5f, 0}}, {0.4f, {0.45f, 1, 0.5f, 0.55f}}, {1, {0.35f, 1, 0.55f, 0}}};
    wall.sizeOverLife = {{0, 0.96f}, {1, 1.03f}};
    wall.properties[P::ScaleY] = VfxValue::Over({{0, 0.3f, kSmooth}, {1, 1.3f, kSmooth}});

    VfxEmitterConfig& spiral = Add(s, "Spirals", VfxRendererType::Ribbon, VfxBlendMode::Additive);
    spiral.path = VfxPath::Spiral;
    spiral.strands = 3;
    spiral.pathRadius = 1.75f;
    spiral.pathAngle = 210.0f;
    spiral.pathRise = 0.85f;
    spiral.origin.offset = {0, 0.1f, 0};
    Life(spiral, 0.95f, 0.95f);
    spiral.ribbonWidth = 0.20f;
    spiral.ribbonMaxPoints = 96;
    spiral.ribbonUvTile = 0.6f;
    spiral.ribbonTaper = 0.5f;
    spiral.emitTime = 3.0f;
    spiral.uvScroll = {-1.0f, 0};
    tint(spiral);
    spiral.emissiveBoost = 2.6f;
    spiral.colorOverLife = {{0, {0.95f, 1, 0.75f, 1}}, {0.3f, {0.5f, 1, 0.5f, 0.9f}}, {1, {0.1f, 0.8f, 0.55f, 0}}};
    spiral.sizeOverLife = {{0, 0.4f, kSmooth}, {0.15f, 1, kSmooth}, {1, 0, kSmooth}};

    VfxEmitterConfig& motes = Sprites(s, "Motes", VfxBlendMode::Additive, 0);
    motes.maxParticles = 200;
    motes.spawnRate = 48.0f;
    motes.shape = Shape::Torus;
    motes.shapeRadius = 1.6f;
    motes.shapeInnerRadius = 0.6f;
    Life(motes, 1.4f, 2.6f);
    Speed(motes, 0.8f, 1.7f);
    motes.dirSpreadDeg = 8.0f;
    Size(motes, 0.06f, 0.16f);
    tint(motes);
    motes.emissiveBoost = 3.4f;
    motes.colorOverLife = {{0, {0.8f, 1, 0.6f, 0}}, {0.2f, {0.7f, 1, 0.55f, 1}}, {0.7f, {1, 0.95f, 0.5f, 0.9f}}, {1, {1, 0.9f, 0.5f, 0}}};
    motes.sizeOverLife = MakeVfxCurve(VfxCurvePreset::Bell, 0.3f, 1.0f);
    VfxForce& orbit = motes.AddForce(Force::Orbit);
    orbit.strength = 70.0f;
    orbit.radius = 1.3f;
    orbit.pull = 0.5f;

    VfxEmitterConfig& stars = Sprites(s, "Stars", VfxBlendMode::Additive, 4);
    stars.maxParticles = 48;
    stars.spawnRate = 9.0f;
    stars.shape = Shape::Torus;
    stars.shapeRadius = 1.4f;
    stars.shapeInnerRadius = 0.7f;
    Life(stars, 0.9f, 1.6f);
    Speed(stars, 1.0f, 1.8f);
    Size(stars, 0.4f, 0.8f);
    tint(stars);
    stars.emissiveBoost = 2.6f;
    stars.colorOverLife = {{0, {0.9f, 1, 0.8f, 0}}, {0.3f, {0.85f, 1, 0.7f, 1}}, {1, {0.6f, 1, 0.5f, 0}}};
    stars.sizeOverLife = MakeVfxCurve(VfxCurvePreset::Bell, 0.1f, 1.0f);
    stars.AddForce(Force::Orbit).strength = 45.0f;
    return s;
}

VfxSystemComponent HeatHazePortal() {
    VfxSystemComponent s;
    s.presetPath = "HeatHazePortal";
    s.duration = 4.0f;
    s.prewarm = 3.0f;
    // Everything turns around the Z axis of the VfxSystem, so the portal stands upright
    const auto disc = [&](const char* name, VfxBlendMode blend, int shape, float size, float turn) -> VfxEmitterConfig& {
        VfxEmitterConfig& e = Sprites(s, name, blend, shape);
        e.maxParticles = 4;
        e.bursts = {{0, 1, 0, 2.0f}};
        e.facing = VfxFacing::Fixed;
        e.localSpace = true;
        Life(e, 4.0f, 4.0f);
        Speed(e, 0, 0);
        Size(e, size, size);
        e.rotationMin = {90, 0, 0};
        e.rotationMax = {90, 0, 0};
        e.sizeOverLife = {{0, 1}};
        e.properties[P::RotationSpeed] = turn;
        return e;
    };
    VfxEmitterConfig& haze = disc("Haze", VfxBlendMode::Distortion, 0, 6.4f, 0.0f);
    haze.distortionStrength = 0.055f;
    haze.uvScroll = {0, 0.4f};
    haze.colorOverLife = {{0, {1, 1, 1, 0}}, {0.5f, {1, 1, 1, 1}}, {1, {1, 1, 1, 0}}};
    VfxEmitterConfig& dark = disc("Abyss", VfxBlendMode::Alpha, 0, 4.3f, 0.0f);
    dark.emissiveBoost = 1.0f;
    dark.colorOverLife = {{0, {0.05f, 0.01f, 0.12f, 0}}, {0.5f, {0.05f, 0.01f, 0.12f, 1}}, {1, {0.05f, 0.01f, 0.12f, 0}}};
    VfxEmitterConfig& swirl = disc("Swirl", VfxBlendMode::Additive, 8, 4.2f, -75.0f);
    swirl.emissiveBoost = 1.7f;
    swirl.colorParamName = "Color";
    swirl.colorOverLife = {{0, {0.45f, 0.2f, 1, 0}}, {0.5f, {0.55f, 0.22f, 1, 0.9f}}, {1, {0.45f, 0.2f, 1, 0}}};
    VfxEmitterConfig& inner = disc("InnerSwirl", VfxBlendMode::Additive, 8, 2.6f, -140.0f);
    inner.emissiveBoost = 2.2f;
    inner.colorParamName = "Color";
    inner.colorOverLife = {{0, {0.85f, 0.35f, 1, 0}}, {0.5f, {0.95f, 0.45f, 1, 0.8f}}, {1, {0.85f, 0.35f, 1, 0}}};

    VfxEmitterConfig& rim = Add(s, "Rim", VfxRendererType::Ribbon, VfxBlendMode::Additive);
    rim.path = VfxPath::Spiral;
    rim.strands = 4;
    rim.pathRadius = 2.05f;
    rim.pathAngle = 420.0f;
    rim.pathTilt = {90, 0, 0};
    Life(rim, 0.42f, 0.42f);
    rim.ribbonWidth = 0.55f;
    rim.ribbonMaxPoints = 96;
    rim.ribbonUvTile = 0.4f;
    rim.ribbonTaper = 0.5f;
    rim.uvScroll = {-1.6f, 0};
    rim.distortionStrength = 0.12f;
    rim.emissiveBoost = 3.2f;
    rim.colorParamName = "Color";
    rim.colorOverLife = {{0, {1, 0.85f, 1, 1}}, {0.35f, {0.85f, 0.35f, 1, 1}}, {1, {0.35f, 0.12f, 1, 0}}};
    rim.sizeOverLife = {{0, 0.5f, kSmooth}, {0.2f, 1, kSmooth}, {1, 0.15f, kSmooth}};
    Dissolve(rim, {{0, 0}, {0.4f, 0.15f}, {1, 0.6f}}, {1, 0.7f, 1});

    VfxEmitterConfig& embers = Sprites(s, "Embers", VfxBlendMode::Additive, 0);
    embers.maxParticles = 360;
    embers.spawnRate = 130.0f;
    embers.path = VfxPath::Spiral;
    embers.strands = 16;
    embers.pathRadius = 2.7f;
    embers.pathAngle = 190.0f;
    embers.pathTilt = {90, 0, 0};
    embers.localSpace = true;
    embers.shape = Shape::Sphere;
    embers.shapeRadius = 0.45f;
    embers.dirSpreadDeg = 180.0f;
    Life(embers, 0.9f, 2.0f);
    Speed(embers, 0.1f, 0.7f);
    Size(embers, 0.05f, 0.15f);
    embers.emissiveBoost = 4.4f;
    embers.colorParamName = "Color";
    embers.colorOverLife = {{0, {0.5f, 0.4f, 1, 0}}, {0.2f, {0.75f, 0.45f, 1, 1}}, {0.7f, {1, 0.45f, 0.95f, 1}}, {1, {1, 0.8f, 1, 0}}};
    embers.sizeOverLife = {{0, 0.4f}, {0.3f, 1}, {1, 0.2f}};
    VfxForce& orbit = embers.AddForce(Force::Orbit);
    orbit.vector = {0, 0, 1};
    orbit.localAxis = true;
    orbit.strength = -120.0f;
    VfxForce& pull = embers.AddForce(Force::Attractor);
    pull.strength = 2.6f;
    pull.radius = 0.0f;
    pull.killRadius = 0.25f;
    return s;
}

} // namespace

// ------------------------------------------------------- the two older ones ---

VfxSystemComponent CreateAnimeSlashExplosionPreset() {
    VfxSystemComponent sys;
    sys.presetPath = "__preset_anime_slash__";
    sys.duration = 2.6f;

    VfxEmitterConfig& ribbon = Add(sys, "SwordRibbon", VfxRendererType::Ribbon, VfxBlendMode::Additive); // Follows WeaponTip or the emitter
    ribbon.dirSpreadDeg = 35.0f;
    Life(ribbon, 0.30f, 0.30f);
    ribbon.ribbonWidth = 0.42f;
    ribbon.ribbonMaxPoints = 56;
    ribbon.ribbonMinSegmentDist = 0.04f;
    ribbon.ribbonUvTile = 1.8f;
    ribbon.uvScroll = {-2.2f, 0.0f};
    ribbon.emissiveBoost = 3.2f;
    ribbon.colorParamName = "SlashColor";
    ribbon.emissiveParamName = "GlowPower";
    ribbon.sizeOverLife = {{0.0f, 1.0f}, {0.65f, 0.55f}, {1.0f, 0.0f}};
    ribbon.colorOverLife = {{0.0f, {0.75f, 0.96f, 1.00f, 1.0f}}, {0.45f, {0.15f, 0.72f, 1.00f, 0.85f}}, {1.0f, {0.35f, 0.20f, 1.00f, 0.0f}}};
    Dissolve(ribbon, {{0.0f, 0.0f}, {0.5f, 0.20f}, {1.0f, 1.0f}}, {1.0f, 1.0f, 1.0f}, 0.16f);

    VfxEmitterConfig& arc = Add(sys, "EnergySlashArc", VfxRendererType::Mesh, VfxBlendMode::Additive);
    arc.dirSpreadDeg = 35.0f;
    arc.maxParticles = 32;
    Once(arc, 0.0f, 1);
    Life(arc, 0.48f, 0.48f);
    Speed(arc, 0.2f, 0.4f);
    Size(arc, 1.6f, 1.9f);
    arc.rotationMin = {-12.0f, 0.0f, -20.0f};
    arc.rotationMax = {12.0f, 360.0f, 20.0f};
    arc.angVelMin = {0.0f, 220.0f, 0.0f};
    arc.angVelMax = {0.0f, 300.0f, 0.0f};
    arc.uvScroll = {1.8f, 0.0f};
    arc.emissiveBoost = 3.8f;
    arc.colorParamName = "SlashColor";
    arc.emissiveParamName = "GlowPower";
    arc.sizeOverLife = {{0.0f, 0.55f}, {0.20f, 1.15f}, {1.0f, 1.45f}};
    arc.colorOverLife = {{0.0f, {0.95f, 0.99f, 1.00f, 1.0f}}, {0.35f, {0.20f, 0.82f, 1.00f, 0.95f}}, {1.0f, {0.42f, 0.18f, 0.98f, 0.0f}}};
    Dissolve(arc, {{0.0f, 0.05f}, {0.45f, 0.20f}, {1.0f, 1.0f}}, {1.0f, 0.98f, 0.85f}, 0.18f);

    VfxEmitterConfig& ring = Add(sys, "ShockwaveRing", VfxRendererType::Ring, VfxBlendMode::Additive);
    ring.dirSpreadDeg = 35.0f;
    ring.maxParticles = 32;
    Once(ring, 0.02f, 1);
    Life(ring, 0.62f, 0.62f);
    Speed(ring, 0.0f, 0.0f);
    Size(ring, 3.6f, 3.6f);
    ring.ringInnerRatio = 0.68f;
    ring.uvScroll = {0.8f, -1.5f};
    ring.emissiveBoost = 3.4f;
    ring.colorParamName = "SlashColor";
    ring.emissiveParamName = "GlowPower";
    ring.sizeOverLife = {{0.0f, 0.12f}, {0.35f, 0.85f}, {1.0f, 1.45f}};
    ring.colorOverLife = {{0.0f, {1.0f, 0.96f, 0.80f, 1.0f}}, {0.40f, {1.0f, 0.52f, 0.14f, 0.90f}}, {1.0f, {0.85f, 0.18f, 0.35f, 0.0f}}};
    Dissolve(ring, {{0.0f, 0.0f}, {0.55f, 0.25f}, {1.0f, 1.0f}}, {1.0f, 0.90f, 0.55f}, 0.15f);

    VfxEmitterConfig& sparks = Sprites(sys, "BouncingSparks", VfxBlendMode::Additive, 1);
    sparks.velocityAligned = true;
    sparks.stretchFactor = 0.24f;
    Once(sparks, 0.0f, 42);
    sparks.shape = VfxSpawnShape::Sphere;
    sparks.shapeRadius = 0.35f;
    sparks.shapeNormalDir = true;
    Life(sparks, 0.75f, 1.45f);
    Speed(sparks, 5.5f, 12.5f);
    Size(sparks, 0.16f, 0.32f);
    sparks.dirSpreadDeg = 75.0f;
    sparks.AddForce(Force::Gravity).vector = {0.0f, -22.0f, 0.0f};
    sparks.AddForce(Force::Drag).strength = 0.45f;
    VfxForce& bounce = sparks.AddForce(Force::Collision);
    bounce.bounce = 0.62f;
    bounce.friction = 0.20f;
    sparks.subEmitters.push_back({Trigger::OnCollision, "ImpactMicroFlash", 2});
    sparks.emissiveBoost = 4.2f;
    sparks.burstScaleParamName = "BurstScale";
    sparks.emissiveParamName = "GlowPower";
    sparks.sizeOverLife = {{0.0f, 1.0f}, {0.75f, 0.75f}, {1.0f, 0.0f}};
    sparks.colorOverLife = {{0.0f, {1.00f, 0.98f, 0.78f, 1.0f}}, {0.40f, {1.00f, 0.56f, 0.14f, 1.0f}}, {1.0f, {0.95f, 0.16f, 0.08f, 0.0f}}};

    VfxEmitterConfig& embers = Sprites(sys, "CurlEmbers", VfxBlendMode::Additive, 0);
    embers.maxParticles = 384;
    embers.spawnRate = 48.0f;
    embers.shape = VfxSpawnShape::Torus;
    embers.shapeRadius = 1.15f;
    embers.shapeInnerRadius = 0.25f;
    Life(embers, 1.1f, 2.1f);
    Speed(embers, 0.6f, 1.6f);
    Size(embers, 0.14f, 0.34f);
    embers.dirSpreadDeg = 35.0f;
    VfxForce& curl = embers.AddForce(Force::CurlNoise);
    curl.strength = 5.5f;
    curl.frequency = 0.85f;
    curl.scrollSpeed = 0.9f;
    VfxForce& attractor = embers.AddForce(Force::Attractor);
    attractor.enabled = false;
    attractor.anchor = {VfxAnchorKind::Point, {0.0f, 2.0f, 0.0f}, 0, {}};
    attractor.positionParam = "AttractorPos";
    VfxForce& vortex = embers.AddForce(Force::Vortex);
    vortex.strength = 4.0f;
    vortex.pull = 0.6f;
    vortex.strengthParam = "VortexSpeed";
    embers.AddForce(Force::Drag).strength = 0.8f;
    embers.emissiveBoost = 2.8f;
    embers.colorParamName = "SlashColor";
    embers.emissiveParamName = "GlowPower";
    embers.sizeOverLife = {{0.0f, 0.0f}, {0.20f, 1.0f}, {0.80f, 0.75f}, {1.0f, 0.0f}};
    embers.colorOverLife = {{0.0f, {0.55f, 0.92f, 1.00f, 0.95f}}, {0.55f, {1.00f, 0.62f, 0.20f, 0.85f}}, {1.0f, {0.95f, 0.20f, 0.45f, 0.0f}}};
    Dissolve(embers, {{0.0f, 0.0f}, {0.65f, 0.15f}, {1.0f, 1.0f}}, {0.95f, 0.98f, 1.0f}, 0.12f);

    VfxEmitterConfig& flash = Sprites(sys, "ImpactMicroFlash", VfxBlendMode::Additive, 2); // Only from BouncingSparks
    flash.dirSpreadDeg = 35.0f;
    flash.maxParticles = 256;
    Life(flash, 0.18f, 0.30f);
    Speed(flash, 0.4f, 1.4f);
    Size(flash, 0.25f, 0.48f);
    flash.emissiveBoost = 3.6f;
    flash.sizeOverLife = {{0.0f, 0.4f}, {0.4f, 1.2f}, {1.0f, 0.0f}};
    flash.colorOverLife = {{0.0f, {1.0f, 0.95f, 0.70f, 1.0f}}, {1.0f, {1.0f, 0.42f, 0.10f, 0.0f}}};
    return sys;
}

// One-shot version without the continuous layers, plus debris
VfxSystemComponent CreateImpactExplosionPreset() {
    VfxSystemComponent sys = CreateAnimeSlashExplosionPreset();
    sys.presetPath = "__preset_impact_explosion__";
    sys.looping = false;
    sys.autoDestroy = true;
    sys.duration = 1.8f;
    for (auto& e : sys.emitters) if (e.name == "SwordRibbon" || e.name == "CurlEmbers") e.enabled = false;

    VfxEmitterConfig& shards = Add(sys, "DebrisShards", VfxRendererType::Mesh, VfxBlendMode::Alpha);
    shards.meshPath = "__shard__";
    shards.maxParticles = 64;
    Once(shards, 0.0f, 14);
    shards.shape = VfxSpawnShape::Sphere;
    shards.shapeRadius = 0.3f;
    shards.shapeNormalDir = true;
    Life(shards, 0.9f, 1.5f);
    Speed(shards, 6.0f, 13.0f);
    Size(shards, 0.20f, 0.42f);
    shards.angVelMin = glm::vec3(-360.0f);
    shards.angVelMax = glm::vec3(360.0f);
    shards.dirSpreadDeg = 80.0f;
    shards.AddForce(Force::Gravity).vector = {0.0f, -24.0f, 0.0f};
    VfxForce& bounce = shards.AddForce(Force::Collision);
    bounce.bounce = 0.48f;
    bounce.friction = 0.35f;
    shards.emissiveBoost = 1.8f;
    shards.sizeOverLife = {{0.0f, 1.0f}, {0.75f, 0.9f}, {1.0f, 0.0f}};
    shards.colorOverLife = {{0.0f, {1.0f, 0.68f, 0.30f, 1.0f}}, {0.5f, {0.42f, 0.36f, 0.48f, 1.0f}}, {1.0f, {0.20f, 0.18f, 0.24f, 0.0f}}};
    Dissolve(shards, {{0.0f, 0.0f}, {0.75f, 0.05f}, {1.0f, 1.0f}}, {1.0f, 0.65f, 0.20f});
    return sys;
}

// ----------------------------------------------------------------------- list ---

const std::vector<VfxBuiltinPreset>& VfxBuiltinPresets() {
    static const std::vector<VfxBuiltinPreset> kPresets = {
        {"SoapBubbles", "Iridescent Soap Bubbles", SoapBubbles},
        {"AquaSparkles", "Aqua Star Sparkles", AquaSparkles},
        {"UnderwaterBubbles", "Underwater Bubble Streams", UnderwaterBubbles},
        {"AnimeFireball", "Anime Fireball + Explosion", AnimeFireball},
        {"ChainLightning", "Chain Lightning Beam", ChainLightning},
        {"SwordSlash", "Sword Slash + Embers", SwordSlash},
        {"HealingAura", "Healing Aura / Level Up", HealingAura},
        {"HeatHazePortal", "Heat Haze Portal", HeatHazePortal},
        {"AnimeSlash", "Anime Slash", CreateAnimeSlashExplosionPreset},
        {"ImpactExplosion", "Impact Explosion", CreateImpactExplosionPreset},
    };
    return kPresets;
}

const VfxBuiltinPreset* FindVfxBuiltinPreset(const std::string& nameOrPath) {
    const auto same = [&](std::string_view name) {
        return nameOrPath.size() == name.size() && std::equal(name.begin(), name.end(), nameOrPath.begin(), [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        });
    };
    const auto& all = VfxBuiltinPresets();
    for (const VfxBuiltinPreset& p : all) if (same(p.name)) return &p;
    if (same("__preset_anime_slash__")) return &all[all.size() - 2];
    if (same("__preset_impact_explosion__")) return &all[all.size() - 1];
    return nullptr;
}

} // namespace velvet
