#include "engine/vfx/VfxSim.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/animation/AnimationSystem.hpp"
#include "engine/physics/PhysicsWorld.hpp"

namespace velvet::vfx {

namespace {

constexpr float kTau = 6.28318530718f;
constexpr size_t kMaxEvents = 2048; // Per step
constexpr int kMaxEventDepth = 4;
constexpr float kSkin = 0.03f;

glm::vec3 Direction(const glm::vec3& v, const glm::vec3& fallback = {0, 1, 0}) {
    const float d = glm::dot(v, v);
    return d > 1e-10f ? v / std::sqrt(d) : fallback;
}

// Any two directions at right angles to `n` and to each other
void Tangents(const glm::vec3& n, glm::vec3& t, glm::vec3& b) {
    t = glm::normalize(glm::cross(std::abs(n.y) < 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0), n));
    b = glm::cross(n, t);
}

glm::vec3 RandomInCone(Rng& rng, const glm::vec3& axis, float degrees) {
    if (degrees <= 0.1f) return axis;
    const float c = glm::mix(std::cos(glm::radians(std::min(degrees, 180.0f))), 1.0f, rng.Next01());
    const float s = std::sqrt(std::max(0.0f, 1.0f - c * c)), a = rng.Next01() * kTau;
    glm::vec3 t, b;
    Tangents(axis, t, b);
    return axis * c + (t * std::cos(a) + b * std::sin(a)) * s;
}

glm::mat4 WithoutScale(glm::mat4 m) {
    for (int i = 0; i < 3; ++i) {
        glm::vec3 axis(0.0f);
        axis[i] = 1.0f;
        m[i] = glm::vec4(Direction(glm::vec3(m[i]), axis), 0.0f);
    }
    return m;
}

glm::mat4 Between(const glm::mat4& a, const glm::mat4& b, float share) { // Without scale
    glm::mat4 m = glm::mat4_cast(glm::slerp(glm::quat_cast(glm::mat3(a)), glm::quat_cast(glm::mat3(b)), share));
    m[3] = glm::mix(a[3], b[3], share);
    return m;
}

// Living particles follow when the size of an effect changes. Those that start at another Instance grow around that one
void Resize(System& s, float factor) {
    for (auto& l : s.layers) {
        const bool own = l->config.origin.kind == VfxAnchorKind::Emitter;
        const glm::vec3 center(own ? s.matrix[3] : l->origin[3]);
        Pool& p = l->pool;
        for (int axis = 0; axis < 3; ++axis) {
            float *const pos = p.lanes[static_cast<size_t>(PosX + axis)], *const velocity = p.lanes[static_cast<size_t>(VelX + axis)];
            for (int i = 0; i < p.count; ++i) { pos[i] = center[axis] + (pos[i] - center[axis]) * factor; velocity[i] *= factor; }
        }
        for (int i = 0; i < p.count; ++i) p.lanes[Size][i] *= factor;
        const auto place = [&](TrailPoint& point) { point.pos = center + (point.pos - center) * factor; point.dist *= factor; };
        for (int k = 0; k < kMaxStrands; ++k) {
            Strand& strand = l->strands[static_cast<size_t>(k)];
            for (int i = 0; i < strand.count; ++i) place(l->Point(k, i));
            place(strand.head);
        }
        if (own) l->origin[3] = glm::vec4(center + (glm::vec3(l->origin[3]) - center) * factor, 1.0f);
    }
}

glm::mat4 Turned(const glm::vec3& up, const glm::vec3& at) {
    glm::vec3 t, b;
    Tangents(up, t, b);
    return {glm::vec4(t, 0), glm::vec4(up, 0), glm::vec4(glm::cross(t, up), 0), glm::vec4(at, 1)};
}

// Rotation (X, then Z, then Y) that turns the Y axis to `n`
void AlignRotation(const Pool& p, int i, const glm::vec3& n) {
    p.lanes[RotX][i] = std::atan2(n.z, n.y);
    p.lanes[RotZ][i] = std::asin(std::clamp(-n.x, -1.0f, 1.0f));
    p.lanes[SpinX][i] = p.lanes[SpinZ][i] = 0.0f;
}

// Offset of the origin on its path, X pointing outwards and Z along the movement
glm::mat4 PathMatrix(const VfxEmitterConfig& e, float time, int strand) {
    if (e.path == VfxPath::None) return glm::mat4(1.0f);
    float angle = kTau * static_cast<float>(strand) / static_cast<float>(std::max(e.strands, 1)), height = 0.0f;
    if (e.path == VfxPath::Swing) {
        const float x = std::clamp(time / std::max(e.pathTime, 0.01f), 0.0f, 1.0f);
        angle += glm::radians(e.pathAngle) * (x * x * (3.0f - 2.0f * x) - 0.5f);
    } else {
        angle += glm::radians(e.pathAngle) * time;
        height = e.pathRise * time;
    }
    if (e.path == VfxPath::Waves) { // A long oval that goes up and down twice on its way
        const glm::vec3 at(std::sin(angle) * e.pathRadius, std::sin(angle * 2.0f) * e.pathRise, -std::cos(angle) * e.pathRadius * 0.5f);
        const glm::vec3 along = Direction({std::cos(angle) * e.pathRadius, std::cos(angle * 2.0f) * e.pathRise * 2.0f, std::sin(angle) * e.pathRadius * 0.5f}, {1, 0, 0});
        const glm::vec3 out = Direction(glm::cross(glm::vec3(0, 1, 0), along), {0, 0, -1});
        return glm::mat4_cast(glm::quat(glm::radians(e.pathTilt))) * glm::mat4(glm::vec4(out, 0), glm::vec4(glm::cross(along, out), 0), glm::vec4(-along, 0), glm::vec4(at, 1));
    }
    const glm::vec3 out(std::sin(angle), 0.0f, -std::cos(angle)), along(std::cos(angle), 0.0f, std::sin(angle));
    const glm::mat4 local(glm::vec4(out, 0), glm::vec4(0, 1, 0, 0), glm::vec4(-along, 0), glm::vec4(out * e.pathRadius + glm::vec3(0, height, 0), 1));
    return glm::mat4_cast(glm::quat(glm::radians(e.pathTilt))) * local;
}

// Ends where it starts, so that a ribbon stays in one piece when the effect repeats
bool Closes(const VfxEmitterConfig& e, float duration) {
    return glm::length(glm::vec3(PathMatrix(e, duration, 0)[3] - PathMatrix(e, 0.0f, 0)[3])) < 0.01f;
}

bool SpawnsParticles(const VfxEmitterConfig& e) {
    return e.rendererType != VfxRendererType::Ribbon && !(e.rendererType == VfxRendererType::Beam && e.beamContinuous);
}

} // namespace

float FloatParam(const VfxSystemComponent& c, const std::string& name, float fallback) {
    if (name.empty()) return fallback;
    const auto it = c.params.find(name);
    return it != c.params.end() && it->second.type == VfxParamType::Float ? it->second.f : fallback;
}

bool VectorParam(const VfxSystemComponent& c, const std::string& name, glm::vec3& out) {
    if (name.empty()) return false;
    const auto it = c.params.find(name);
    if (it == c.params.end() || it->second.type == VfxParamType::Float) return false;
    out = it->second.v;
    return true;
}

// The curl of three value-noise potentials, with exact derivatives, so it costs a single lookup of 8 corners
glm::vec3 CurlNoise(const glm::vec3& p) {
    const glm::vec3 cell = glm::floor(p), f = p - cell;
    const glm::vec3 w = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f), d = 30.0f * f * f * (f * (f - 2.0f) + 1.0f);
    const uint32_t x = static_cast<uint32_t>(static_cast<int>(cell.x)), y = static_cast<uint32_t>(static_cast<int>(cell.y)), z = static_cast<uint32_t>(static_cast<int>(cell.z));
    glm::vec3 byX(0.0f), byY(0.0f), byZ(0.0f);
    for (uint32_t i = 0; i < 8; ++i) {
        const uint32_t cx = i & 1u, cy = (i >> 1) & 1u, cz = i >> 2;
        uint32_t h = (x + cx) * 374761393u + (y + cy) * 668265263u + (z + cz) * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= h >> 16;
        const glm::vec3 v = glm::vec3(static_cast<float>(h & 1023u), static_cast<float>((h >> 10) & 1023u), static_cast<float>(h >> 22)) * (2.0f / 1023.0f) - 1.0f;
        const float wx = cx ? w.x : 1.0f - w.x, wy = cy ? w.y : 1.0f - w.y, wz = cz ? w.z : 1.0f - w.z;
        byX += v * ((cx ? d.x : -d.x) * wy * wz);
        byY += v * ((cy ? d.y : -d.y) * wx * wz);
        byZ += v * ((cz ? d.z : -d.z) * wx * wy);
    }
    return {byY.z - byZ.y, byZ.x - byX.z, byX.y - byY.x};
}

// ------------------------------------------------------------- compiled data ---

void Value::Compile(const VfxValue& v) {
    mode = v.mode;
    a = v.a;
    b = v.b;
    if (mode == VfxValueMode::Curve)
        for (int i = 0; i < kTableSize + 2; ++i) table.values[static_cast<size_t>(i)] = EvaluateCurve(v.curve, static_cast<float>(i) / kTableSize, v.a);
}

float Value::Highest() const {
    if (mode == VfxValueMode::Constant) return std::abs(a);
    if (mode == VfxValueMode::Random) return std::max(std::abs(a), std::abs(b));
    float high = 0.0f;
    for (const float v : table.values) high = std::max(high, std::abs(v));
    return high;
}

void Pool::Resize(int newCapacity) {
    newCapacity = (newCapacity + 7) & ~7;
    if (newCapacity == capacity) return;
    auto bigger = std::make_unique<float[]>(static_cast<size_t>(newCapacity) * kLaneCount);
    count = std::min(count, newCapacity);
    for (int i = 0; i < kLaneCount; ++i) {
        float* lane = bigger.get() + static_cast<size_t>(i) * static_cast<size_t>(newCapacity);
        if (count > 0) std::copy_n(lanes[static_cast<size_t>(i)], count, lane);
        lanes[static_cast<size_t>(i)] = lane;
    }
    memory = std::move(bigger);
    capacity = newCapacity;
}

void Layer::Clear() {
    pool.count = 0;
    strands.fill({});
    std::fill(burstsFired.begin(), burstsFired.end(), 0);
    spawnRest = moveRest = age = 0.0f;
    hasLastOrigin = active = hasBounds = false;
}

void System::Clear() {
    for (auto& l : layers) l->Clear();
    hasBounds = false;
}

Simulator::Simulator() { m_events.reserve(kMaxEvents); }

VfxMeshData Simulator::LoadMesh(const std::string& path, AnimationManager* anim) const {
    VfxMeshData mesh = BuildVfxMesh(path);
    std::vector<glm::vec3> positions, normals;
    std::vector<glm::vec2> uvs;
    if (mesh.IsEmpty() && anim && anim->GetStaticMeshTriangles(path, positions, normals, uvs, mesh.indices)) {
        mesh.vertices.resize(positions.size());
        for (size_t i = 0; i < positions.size(); ++i)
            mesh.vertices[i] = {positions[i], i < normals.size() ? normals[i] : glm::vec3(0, 1, 0), i < uvs.size() ? uvs[i] : glm::vec2(0.0f)};
    }
    return mesh;
}

void Simulator::ForgetMesh(const std::string& path) {
    if (path.empty()) m_surfaces.clear();
    else m_surfaces.erase(path);
    ++m_surfaceVersion;
}

void Simulator::Compile(const System& s, Layer& l, const VfxEmitterConfig& given, AnimationManager* anim) {
    if (!(l.source == given)) l.source = given;
    l.config = l.source;
    Adjust(l.config, s.scale, s.amount);
    l.perOne = MakesOne(given) ? s.amount : 1.0f;
    const VfxEmitterConfig& c = l.config;
    for (size_t i = 0; i < kVfxPropertyCount; ++i) l.properties[i].Compile(c.properties.values[i]);
    float sizeHigh = 0.0f;
    for (int i = 0; i < kTableSize + 2; ++i) {
        const float t = std::min(static_cast<float>(i) / kTableSize, 1.0f);
        const size_t at = static_cast<size_t>(i);
        l.size.values[at] = EvaluateCurve(c.sizeOverLife, t, 1.0f);
        l.dissolve.values[at] = EvaluateCurve(c.dissolveOverLife, t, 0.0f);
        const glm::vec4 color = EvaluateGradient(c.colorOverLife, t);
        const glm::vec3 light = LinearHdr(glm::vec3(color));
        l.color.values[at] = glm::vec4(c.customFragPath.empty() ? light : Retint(light, s.tint), color.a); // The built-in shaders do it per pixel
        sizeHigh = std::max(sizeHigh, std::abs(l.size.values[at]));
    }
    l.largest = sizeHigh * std::max({l.Property(VfxProperty::ScaleX).Highest(), l.Property(VfxProperty::ScaleY).Highest(), l.Property(VfxProperty::ScaleZ).Highest()});
    l.forces.resize(c.forces.size());
    for (size_t i = 0; i < c.forces.size(); ++i) l.forces[i].strength.Compile(c.forces[i].strength);
    l.burstsFired.resize(c.bursts.size(), 0);

    const int room = s.amount > 1.0f ? std::max(c.maxParticles, static_cast<int>(std::min(static_cast<float>(c.maxParticles) * std::ceil(s.amount), static_cast<float>(kVfxMaxLayerParticles)))) : c.maxParticles;
    l.pool.Resize(SpawnsParticles(c) ? room : 0);
    const int trail = c.rendererType == VfxRendererType::Ribbon ? c.ribbonMaxPoints : 0;
    if (trail != l.trailCapacity) {
        l.trail = trail > 0 ? std::make_unique<TrailPoint[]>(static_cast<size_t>(trail) * kMaxStrands) : nullptr;
        l.trailCapacity = trail;
        l.strands.fill({});
    }

    l.surface = nullptr;
    l.surfaceVersion = m_surfaceVersion;
    l.surfaceMissing = false;
    if (c.shape == VfxSpawnShape::MeshSurface) {
        const std::string& path = c.shapeMeshPath.empty() ? c.meshPath : c.shapeMeshPath;
        std::unique_ptr<VfxMeshData>& mesh = m_surfaces[path];
        if (!mesh) {
            mesh = std::make_unique<VfxMeshData>(LoadMesh(path, anim));
            mesh->MeasureAreas();
        }
        if (!mesh->IsEmpty()) l.surface = mesh.get();
        else if (!anim) { m_surfaces.erase(path); l.surfaceMissing = true; } // Try again once there is a loader
    }
    l.prepared = true;
}

void Simulator::Prepare(System& s, const VfxSystemComponent& c, AnimationManager* anim) {
    bool changed = s.layers.size() != c.emitters.size();
    if (changed) {
        const size_t before = s.layers.size();
        s.layers.resize(c.emitters.size());
        for (size_t i = before; i < s.layers.size(); ++i) {
            s.layers[i] = std::make_unique<Layer>();
            s.layers[i]->rng.Seed(s.seed + static_cast<uint32_t>(i) * 7919u);
        }
    }
    const float scale = SizeOf(c), amount = AmountOf(c);
    const Tint tint = TintOf(c);
    const bool adjusted = scale != s.scale || amount != s.amount, tinted = !(tint == s.tint);
    if (scale != s.scale && s.hasMatrix) Resize(s, scale / s.scale);
    s.scale = scale;
    s.amount = amount;
    s.tint = tint;

    int largest = 0;
    for (size_t i = 0; i < c.emitters.size(); ++i) {
        Layer& l = *s.layers[i];
        if (!l.prepared || adjusted || (tinted && !l.config.customFragPath.empty()) || !(l.source == c.emitters[i]) || (l.config.shape == VfxSpawnShape::MeshSurface && l.surfaceVersion != m_surfaceVersion) || (l.surfaceMissing && anim)) {
            Compile(s, l, c.emitters[i], anim);
            changed = true;
        }
        l.sizeScale = std::max(0.0f, FloatParam(c, l.config.sizeParamName, 1.0f));
        largest = std::max(largest, l.pool.capacity);
    }
    if (!changed) return;
    for (auto& l : s.layers) {
        l->subTargets.assign(l->config.subEmitters.size(), -1);
        for (size_t i = 0; i < l->subTargets.size(); ++i)
            for (size_t t = 0; t < c.emitters.size(); ++t)
                if (c.emitters[t].name == l->config.subEmitters[i].target) { l->subTargets[i] = static_cast<int>(t); break; }
    }
    if (static_cast<size_t>(largest) > m_ages.size())
        for (std::vector<float>* lane : {&m_ages, &m_factor, &m_strength, &m_speed, &m_shift[0], &m_shift[1], &m_shift[2]}) lane->resize(static_cast<size_t>(largest));
}

void Simulator::Reset(System& s, const VfxSystemComponent& c, uint64_t uuid) const {
    s.seed = c.seed ? c.seed : static_cast<uint32_t>(uuid ^ (uuid >> 32)) | 1u;
    s.Clear();
    for (size_t i = 0; i < s.layers.size(); ++i) s.layers[i]->rng.Seed(s.seed + static_cast<uint32_t>(i) * 7919u);
    s.time = s.elapsed = 0.0f;
    s.fixedSteps = 0;
    s.emitting = true;
    s.started = s.hasMatrix = false;
}

// -------------------------------------------------------------------- places ---

glm::mat4 Simulator::SystemMatrix(const VfxSystemComponent& c, entt::entity e, const Frame& f) const {
    glm::mat4 base;
    const entt::entity parent = c.attachBone.empty() || !f.anim ? entt::null : f.world.Registry().get<HierarchyComponent>(e).parent;
    if (parent == entt::null || !f.anim->GetBoneWorldMatrix(f.world, parent, c.attachBone, base)) base = f.world.GetWorldMatrix(e);
    return WithoutScale(glm::translate(base, c.localOffset));
}

glm::mat4 Simulator::Anchor(const VfxAnchor& a, const VfxSystemComponent& c, const System& s, const Frame& f) const {
    if (a.kind == VfxAnchorKind::Target && c.hasTarget && c.target.kind != VfxAnchorKind::Target) return Anchor(c.target, c, s, f);
    if (a.kind == VfxAnchorKind::Point) return glm::translate(glm::mat4(1.0f), a.offset);
    if (a.kind == VfxAnchorKind::Instance) {
        const entt::entity e = f.world.FindByUuid(a.instance);
        if (e != entt::null) {
            glm::mat4 m;
            if (a.bone.empty() || !f.anim || !f.anim->GetBoneWorldMatrix(f.world, e, a.bone, m)) m = f.world.GetWorldMatrix(e);
            return glm::translate(WithoutScale(m), a.offset);
        }
    }
    return glm::translate(s.matrix, a.offset);
}

bool Simulator::Cast(const Frame& f, const glm::vec3& from, const glm::vec3& move, Hit& hit) const {
    if (f.physics && f.physics->IsRunning()) {
        const auto found = f.physics->Raycast(f.world, from, move);
        if (found) hit = {found->position, found->normal};
        return found.has_value();
    }
    const glm::vec3 to = from + move;
    if (const auto floor = floors.find(&f.world); floor != floors.end()) {
        if (to.y > floor->second || from.y < floor->second - 0.05f || move.y >= 0.0f) return false;
        hit = {from + move * std::clamp((from.y - floor->second) / -move.y, 0.0f, 1.0f), {0, 1, 0}};
        return true;
    }
    float y = 0.0f;
    glm::vec3 normal(0, 1, 0);
    if (!ground || !ground(f.world, to.x, to.z, y, normal) || to.y > y || from.y < y - 1.0f) return false;
    hit = {{to.x, y, to.z}, normal};
    return true;
}

// ------------------------------------------------------------------ spawning ---

void Simulator::AddEvents(Layer& l, VfxSubEmitterTrigger trigger, const glm::vec3& pos, const glm::vec3& normal, const glm::vec3& velocity, int depth) {
    if (depth >= kMaxEventDepth) return;
    for (size_t i = 0; i < l.config.subEmitters.size(); ++i) {
        const VfxSubEmitter& sub = l.config.subEmitters[i];
        if (sub.trigger != trigger || l.subTargets[i] < 0 || sub.count <= 0) continue;
        if (sub.chance < 1.0f && l.rng.Next01() >= sub.chance) continue;
        const int count = l.perOne == 1.0f ? sub.count : std::max(1, static_cast<int>(std::lround(static_cast<float>(sub.count) * l.perOne)));
        if (m_events.size() < kMaxEvents) m_events.push_back({l.subTargets[i], count, depth, pos, normal, velocity * sub.inheritVelocity});
    }
}

void Simulator::RunEvents(System& s, const Frame& f) {
    for (size_t i = 0; i < m_events.size(); ++i) { // Grows while it runs
        const Event event = m_events[i];
        Layer& l = *s.layers[static_cast<size_t>(event.layer)];
        if (!l.config.enabled || !SpawnsParticles(l.config)) continue;
        const glm::mat4 at = Turned(event.normal, event.pos);
        for (int n = std::min(event.count, l.pool.capacity - l.pool.count); n > 0; --n) Spawn(s, l, f, at, {}, 0.0f, &event);
    }
    m_events.clear();
}

bool Simulator::OnBone(System& s, Layer& l, const Frame& f, glm::vec3& pos) {
    if (!f.anim) return false;
    const entt::entity owner = l.config.origin.kind == VfxAnchorKind::Instance ? f.world.FindByUuid(l.config.origin.instance)
                             : f.world.IsValid(m_entity) ? f.world.Registry().get<HierarchyComponent>(m_entity).parent : entt::null;
    const int count = owner == entt::null ? 0 : f.anim->GetPosedBoneCount(f.world, owner);
    if (count == 0) return false;
    const int named = l.config.shapeBone.empty() ? -1 : f.anim->FindPosedBone(f.world, owner, l.config.shapeBone);
    // A random point between a bone and the one it hangs on
    glm::mat4 bone, above;
    int parent = -1;
    const int start = static_cast<int>(l.rng.Next() % static_cast<uint32_t>(count));
    for (int i = 0; i < count; ++i) {
        if (!f.anim->GetPosedBone(f.world, owner, (start + i) % count, bone, &parent)) return false;
        if (parent < 0 || (named >= 0 && parent != named)) continue;
        f.anim->GetPosedBone(f.world, owner, parent, above);
        pos = glm::mix(glm::vec3(above[3]), glm::vec3(bone[3]), l.rng.Next01());
        return true;
    }
    f.anim->GetPosedBone(f.world, owner, std::max(named, 0), bone);
    pos = glm::vec3(bone[3]);
    (void)s;
    return true;
}

void Simulator::Spawn(System& s, Layer& l, const Frame& f, const glm::mat4& at, const glm::vec3& emitterVelocity, float age, const Event* from) {
    Pool& p = l.pool;
    if (p.count >= p.capacity || liveParticles >= maxParticles) return;
    const VfxEmitterConfig& e = l.config;
    Rng& rng = l.rng;

    glm::vec3 offset(0.0f), normal = e.baseDirection;
    bool inWorld = false;
    switch (e.shape) {
        case VfxSpawnShape::Point: break;
        case VfxSpawnShape::Sphere:
        case VfxSpawnShape::Hemisphere:
            normal = RandomInCone(rng, {0, 1, 0}, e.shape == VfxSpawnShape::Sphere ? 180.0f : 90.0f);
            offset = normal * (e.shapeRadius * (e.shapeShell ? 1.0f : std::cbrt(rng.Next01())));
            break;
        case VfxSpawnShape::Box:
            offset = rng.Range(-e.shapeBoxExtents, e.shapeBoxExtents);
            if (e.shapeShell) {
                const glm::vec3 area(e.shapeBoxExtents.y * e.shapeBoxExtents.z, e.shapeBoxExtents.x * e.shapeBoxExtents.z, e.shapeBoxExtents.x * e.shapeBoxExtents.y);
                const float pick = rng.Next01() * (area.x + area.y + area.z);
                const int axis = pick < area.x ? 0 : pick < area.x + area.y ? 1 : 2;
                normal = glm::vec3(0.0f);
                normal[axis] = rng.Next01() < 0.5f ? -1.0f : 1.0f;
                offset[axis] = normal[axis] * e.shapeBoxExtents[axis];
            } else {
                normal = Direction(offset);
            }
            break;
        case VfxSpawnShape::Cone: {
            const float a = rng.Next01() * kTau, r = e.shapeRadius * std::sqrt(rng.Next01());
            offset = {std::cos(a) * r, 0.0f, std::sin(a) * r};
            normal = RandomInCone(rng, Direction(e.baseDirection), e.coneAngleDeg);
            break;
        }
        case VfxSpawnShape::Torus: {
            const float a = rng.Next01() * kTau, b = rng.Next01() * kTau, tube = e.shapeInnerRadius * (e.shapeShell ? 1.0f : std::sqrt(rng.Next01()));
            const glm::vec3 out(std::cos(a), 0.0f, std::sin(a));
            normal = out * std::cos(b) + glm::vec3(0, std::sin(b), 0);
            offset = out * e.shapeRadius + normal * tube;
            break;
        }
        case VfxSpawnShape::MeshSurface:
            if (l.surface) {
                const float pick = rng.Next01(), u = rng.Next01();
                l.surface->PointOnSurface(pick, u, rng.Next01(), offset, normal);
                offset *= e.shapeRadius;
            }
            break;
        case VfxSpawnShape::SkinnedBone: {
            inWorld = OnBone(s, l, f, offset);
            normal = RandomInCone(rng, {0, 1, 0}, 180.0f);
            offset += normal * (e.shapeRadius * std::sqrt(rng.Next01()));
            break;
        }
        case VfxSpawnShape::TerrainSurface: {
            const float a = rng.Next01() * kTau, r = e.shapeRadius * std::sqrt(rng.Next01());
            const glm::vec3 around = glm::vec3(at * glm::vec4(std::cos(a) * r, 0.0f, std::sin(a) * r, 1.0f));
            const float reach = std::max(24.0f, e.shapeRadius * 2.0f);
            Hit hit;
            normal = {0, 1, 0};
            offset = around;
            inWorld = true;
            if (Cast(f, around + glm::vec3(0, reach, 0), {0, -2.0f * reach, 0}, hit)) { offset = hit.pos; normal = hit.normal; }
            else if (f.physics && f.physics->IsRunning()) return; // No ground here
            break;
        }
    }

    const glm::mat3 turn(at);
    glm::vec3 pos = inWorld ? offset : glm::vec3(at * glm::vec4(offset, 1.0f));
    if (!inWorld) normal = turn * normal;
    normal = Direction(normal);
    const bool outward = e.shapeNormalDir || e.shape == VfxSpawnShape::Cone;
    const glm::vec3 direction = RandomInCone(rng, outward ? normal : Direction(turn * e.baseDirection), e.dirSpreadDeg);
    glm::vec3 velocity = direction * rng.Range(e.speedMin, e.speedMax) + emitterVelocity * e.inheritVelocity;
    if (from) velocity += from->velocity;

    const float life = std::max(0.02f, rng.Range(e.lifetimeMin, e.lifetimeMax));
    const glm::vec3 rotation = glm::radians(rng.Range(e.rotationMin, e.rotationMax)), spin = glm::radians(rng.Range(e.angVelMin, e.angVelMax));
    const float size = rng.Range(e.sizeMin, e.sizeMax), seed = rng.Next01();
    if (age >= life) return;

    const int i = p.count++;
    ++liveParticles;
    pos += velocity * (l.Property(VfxProperty::VelocityMultiplier).At(0.0f, seed, 3) * age);
    const float values[] = {pos.x, pos.y, pos.z, velocity.x, velocity.y, velocity.z, rotation.x, rotation.y, rotation.z, spin.x, spin.y, spin.z, age, 1.0f / life, size, seed, 0.0f};
    static_assert(std::size(values) == kLaneCount);
    for (size_t lane = 0; lane < kLaneCount; ++lane) p.lanes[lane][i] = values[lane];
    if (e.alignToNormal) AlignRotation(p, i, normal);
    if (!e.subEmitters.empty())
        AddEvents(l, VfxSubEmitterTrigger::OnSpawn, e.rendererType == VfxRendererType::Beam ? l.beamEnd : pos, normal, velocity, from ? from->depth + 1 : 0);
}

// Everything that spawns between two moments of the loop. `late` is what is left of the step after `to`.
void Simulator::Emit(System& s, Layer& l, const VfxSystemComponent& c, const Frame& f, float from, float to, float late) {
    const VfxEmitterConfig& e = l.config;
    const float before = from - e.startDelay, now = to - e.startDelay;
    float end = e.emitTime > 0.0f ? e.emitTime : 1e9f;
    if (e.path == VfxPath::Swing) end = std::min(end, e.pathTime);
    l.age = now;
    l.active = e.enabled && now > 0.0f && before < end && s.amount > 0.0f;
    if (e.rendererType == VfxRendererType::Ribbon) return Trail(s, l, f, before, now);
    if (!l.active || !SpawnsParticles(e)) return;

    const glm::vec3 last(l.lastOrigin[3]), travel = glm::vec3(l.origin[3]) - last;
    const glm::vec3 velocity = f.dt > 1e-6f ? travel / f.dt : glm::vec3(0.0f);
    const auto spawnAt = [&](float time) {
        glm::mat4 at = l.origin;
        const float share = now > before ? std::clamp((time - before) / (now - before), 0.0f, 1.0f) : 1.0f;
        at[3] = glm::vec4(last + travel * share, 1.0f);
        if (e.path != VfxPath::None) at = at * PathMatrix(e, time, e.strands > 1 ? static_cast<int>(l.rng.Next() % static_cast<uint32_t>(e.strands)) : 0);
        Spawn(s, l, f, at, velocity, now - time + late, nullptr);
    };

    const float a = std::max(before, 0.0f), b = std::min(now, end);
    const float expected = std::max(0.0f, e.spawnRate * FloatParam(c, e.rateParamName, 1.0f) * f.spawnScale * s.amount) * (b - a);
    if (expected > 0.0f) {
        const float rest = l.spawnRest, sum = rest + expected;
        const int count = static_cast<int>(sum);
        l.spawnRest = sum - static_cast<float>(count);
        for (int i = std::max(0, count - l.pool.capacity); i < count; ++i) spawnAt(a + (b - a) * std::clamp((static_cast<float>(i + 1) - rest) / expected, 0.0f, 1.0f));
    }
    if (e.spawnPerMeter > 0.0f) {
        const float rest = l.moveRest, amount = glm::length(travel) * e.spawnPerMeter * f.spawnScale * s.amount, sum = std::min(rest + amount, 4096.0f);
        const int count = static_cast<int>(sum);
        l.moveRest = sum - static_cast<float>(count);
        for (int i = 0; i < count; ++i) spawnAt(before + (now - before) * std::clamp((static_cast<float>(i + 1) - rest) / amount, 0.0f, 1.0f));
    }
    for (size_t i = 0; i < e.bursts.size(); ++i) {
        const VfxBurst& burst = e.bursts[i];
        int& fired = l.burstsFired[i];
        while (burst.cycles <= 0 || fired < burst.cycles) {
            const float time = burst.time + static_cast<float>(fired) * std::max(burst.interval, 0.01f);
            if (time > b) break;
            if (++fired > 1 && time < before) continue; // Missed while it did not run
            const float scaled = static_cast<float>(burst.count) * std::max(0.0f, FloatParam(c, e.burstScaleParamName, 1.0f)) * f.spawnScale * (burst.count > 1 ? s.amount : 1.0f);
            for (int n = std::clamp(static_cast<int>(std::lround(scaled)), 1, std::max(1, l.pool.capacity)); n > 0; --n) spawnAt(std::max(time, before));
        }
    }
}

void Simulator::Burst(System& s, const VfxSystemComponent& c, entt::entity e, const Frame& f, int count, const std::string& layer) {
    m_entity = e;
    if (s.amount <= 0.0f) return;
    if (!s.hasMatrix) {
        s.matrix = SystemMatrix(c, e, f);
        s.start = glm::vec3(s.matrix[3]);
        s.hasMatrix = true;
    }
    for (auto& l : s.layers) {
        if (!l->config.enabled || !SpawnsParticles(l->config) || (!layer.empty() && l->config.name != layer)) continue;
        const glm::mat4 at = Anchor(l->config.origin, c, s, f);
        const float scaled = static_cast<float>(count) * std::max(0.0f, FloatParam(c, l->config.burstScaleParamName, 1.0f)) * (count > 1 ? s.amount : 1.0f);
        for (int n = std::clamp(static_cast<int>(std::lround(scaled)), 1, std::max(1, l->pool.capacity)); n > 0; --n) Spawn(s, *l, f, at, {}, 0.0f, nullptr);
    }
    RunEvents(s, f);
}

void Simulator::Trail(System& s, Layer& l, const Frame& f, float from, float to) {
    const VfxEmitterConfig& e = l.config;
    const float life = std::max(e.lifetimeMax, 0.05f);
    const auto push = [&](int k, const TrailPoint& point) {
        Strand& strand = l.strands[static_cast<size_t>(k)];
        if (strand.count == l.trailCapacity) { strand.first = (strand.first + 1) % l.trailCapacity; --strand.count; }
        l.Point(k, strand.count++) = point;
    };
    const int steps = e.path == VfxPath::None ? 1 : 6;
    const glm::vec3 last(l.lastOrigin[3]), travel = glm::vec3(l.origin[3]) - last;
    for (int k = 0; k < kMaxStrands; ++k) {
        Strand& strand = l.strands[static_cast<size_t>(k)];
        const bool moving = l.active && k < e.strands;
        for (int step = 1; moving && step <= steps; ++step) {
            const float share = static_cast<float>(step) / static_cast<float>(steps), time = from + (to - from) * share;
            glm::mat4 at = l.origin;
            at[3] = glm::vec4(last + travel * share, 1.0f);
            at = at * PathMatrix(e, std::max(time, 0.0f), k);
            TrailPoint point{glm::vec3(at[3]), Direction(glm::mat3(at) * e.ribbonCustomAxis), s.elapsed - (to - time), 0.0f, !strand.open};
            if (strand.open && strand.count > 0) {
                const TrailPoint& newest = l.Point(k, strand.count - 1);
                const float distance = glm::length(point.pos - newest.pos);
                point.dist = newest.dist + distance;
                if (distance >= std::max(e.ribbonMinSegmentDist, 0.005f)) push(k, point);
            } else {
                point.start = true;
                push(k, point);
            }
            strand.head = point;
            strand.open = true;
        }
        if (!moving && strand.open) {
            if (strand.count > 0 && strand.head.pos != l.Point(k, strand.count - 1).pos) { strand.head.start = false; push(k, strand.head); }
            strand.open = false;
        }
        while (strand.count > 0 && s.elapsed - l.Point(k, 0).birth > life) { strand.first = (strand.first + 1) % l.trailCapacity; --strand.count; }
    }
    (void)f;
}

// ---------------------------------------------------------------- simulation ---

void Simulator::Evaluate(const Value& v, int salt, const Pool& p, std::vector<float>& lane) const {
    float* out = lane.data();
    const int n = p.count;
    if (v.mode == VfxValueMode::Constant) std::fill_n(out, n, v.a);
    else if (v.mode == VfxValueMode::Curve) for (int i = 0; i < n; ++i) out[i] = v.table.At(m_ages[static_cast<size_t>(i)]);
    else for (int i = 0; i < n; ++i) out[i] = v.At(0.0f, p.lanes[Seed][i], salt);
}

void Simulator::Collide(Layer& l, const VfxForce& force, const Frame& f, bool shifted, float scale) {
    Pool& p = l.pool;
    auto& lane = p.lanes;
    const bool mesh = l.config.rendererType == VfxRendererType::Mesh;
    for (int i = 0; i < p.count;) {
        if (lane[Stuck][i] > 0.0f) { ++i; continue; }
        const size_t at = static_cast<size_t>(i);
        const glm::vec3 pos = p.Position(i), velocity = p.Velocity(i);
        glm::vec3 move = velocity * (m_speed[at] * f.dt);
        if (shifted) move += glm::vec3(m_shift[0][at], m_shift[1][at], m_shift[2][at]);
        const float length = glm::length(move);
        if (length < 1e-5f) { ++i; continue; }
        const float skin = mesh ? std::max(kSkin * scale, lane[Size][i] * l.size.At(m_ages[at]) * l.sizeScale * 0.3f) : kSkin * scale;
        glm::vec3 next = pos + move;
        Hit hit;
        bool gone = false;
        if (Cast(f, pos, move * ((length + skin) / length), hit)) {
            const float into = glm::dot(velocity, hit.normal);
            glm::vec3 after = velocity - hit.normal * into;
            next = hit.pos + hit.normal * skin;
            switch (force.collision) {
                case VfxCollisionMode::Bounce: {
                    const float keep = std::clamp(1.0f - force.friction, 0.0f, 1.0f);
                    after *= keep;
                    if (into < -0.8f * scale) after -= hit.normal * (into * std::clamp(force.bounce, 0.0f, 1.2f));
                    else if (hit.normal.y > 0.6f && glm::dot(after, after) < 0.04f * scale * scale) { after = glm::vec3(0.0f); lane[Stuck][i] = 1.0f; } // Came to rest
                    for (const Lane spin : {SpinX, SpinY, SpinZ}) lane[spin][i] *= lane[Stuck][i] > 0.0f ? 0.0f : keep;
                    break;
                }
                case VfxCollisionMode::Slide:
                    after *= std::exp(-std::max(force.friction, 0.0f) * 8.0f * f.dt);
                    break;
                case VfxCollisionMode::Stick:
                    after = glm::vec3(0.0f);
                    next = hit.pos + hit.normal * (0.02f * scale);
                    lane[Stuck][i] = 1.0f;
                    lane[SpinX][i] = lane[SpinY][i] = lane[SpinZ][i] = 0.0f;
                    break;
            }
            if (force.alignToNormal) AlignRotation(p, i, hit.normal);
            if (into < -0.8f * scale || force.killOnHit) AddEvents(l, VfxSubEmitterTrigger::OnCollision, hit.pos + hit.normal * (0.04f * scale), hit.normal, after, 0);
            if (force.killOnHit) {
                AddEvents(l, VfxSubEmitterTrigger::OnDeath, hit.pos + hit.normal * (0.04f * scale), hit.normal, after, 0);
                gone = true;
            }
            lane[VelX][i] = after.x; lane[VelY][i] = after.y; lane[VelZ][i] = after.z;
        }
        if (gone) { // The scratch lanes have to stay in step with the pool
            const size_t last = static_cast<size_t>(p.count - 1);
            m_ages[at] = m_ages[last];
            m_speed[at] = m_speed[last];
            if (shifted) for (auto& shift : m_shift) shift[at] = shift[last];
            p.Kill(i);
            continue;
        }
        lane[PosX][i] = next.x; lane[PosY][i] = next.y; lane[PosZ][i] = next.z;
        ++i;
    }
}

void Simulator::Simulate(System& s, Layer& l, const VfxSystemComponent& c, const Frame& f, const glm::mat4& moved) {
    Pool& p = l.pool;
    const VfxEmitterConfig& e = l.config;
    const float dt = f.dt;
    if (p.count == 0) return;
    float *const px = p.lanes[PosX], *const py = p.lanes[PosY], *const pz = p.lanes[PosZ];
    float *const vx = p.lanes[VelX], *const vy = p.lanes[VelY], *const vz = p.lanes[VelZ];
    float *const age = p.lanes[Age], *const invLife = p.lanes[InvLife];

    if (e.localSpace && moved != glm::mat4(1.0f)) {
        const glm::mat3 turn(moved);
        for (int i = 0; i < p.count; ++i) {
            const glm::vec3 pos = glm::vec3(moved * glm::vec4(p.Position(i), 1.0f)), velocity = turn * p.Velocity(i);
            px[i] = pos.x; py[i] = pos.y; pz[i] = pos.z;
            vx[i] = velocity.x; vy[i] = velocity.y; vz[i] = velocity.z;
        }
    }

    bool onDeath = false, onInterval = false;
    for (const VfxSubEmitter& sub : e.subEmitters) {
        onDeath |= sub.trigger == VfxSubEmitterTrigger::OnDeath;
        onInterval |= sub.trigger == VfxSubEmitterTrigger::OnInterval;
    }
    for (int i = 0; i < p.count; ++i) age[i] += dt;
    for (int i = 0; i < p.count;) {
        if (age[i] * invLife[i] < 1.0f) { ++i; continue; }
        if (onDeath) AddEvents(l, VfxSubEmitterTrigger::OnDeath, p.Position(i), {0, 1, 0}, p.Velocity(i), 0);
        p.Kill(i);
    }
    const int n = p.count;
    if (n == 0) return;
    if (onInterval) {
        for (size_t k = 0; k < e.subEmitters.size(); ++k) {
            const VfxSubEmitter& sub = e.subEmitters[k];
            if (sub.trigger != VfxSubEmitterTrigger::OnInterval || l.subTargets[k] < 0 || sub.count <= 0) continue;
            const float perSecond = l.perOne / std::max(sub.interval, 0.005f);
            for (int i = 0; i < n; ++i) {
                const int times = static_cast<int>(age[i] * perSecond) - static_cast<int>((age[i] - dt) * perSecond);
                for (int t = 0; t < std::min(times, 8) && m_events.size() < kMaxEvents; ++t) {
                    if (sub.chance < 1.0f && l.rng.Next01() >= sub.chance) continue;
                    const glm::vec3 velocity = p.Velocity(i);
                    m_events.push_back({l.subTargets[k], sub.count, 0, p.Position(i) - velocity * (dt * static_cast<float>(t) / static_cast<float>(times)), Direction(velocity), velocity * sub.inheritVelocity});
                }
            }
        }
    }
    float* const ages = m_ages.data();
    for (int i = 0; i < n; ++i) ages[i] = age[i] * invLife[i];

    const VfxForce* collision = nullptr;
    bool shifted = false;
    float *const strength = m_strength.data(), *const factor = m_factor.data();
    // Strength of a force per particle, with the layer's multiplier
    const auto strengthOf = [&](size_t index, VfxProperty multiplier) {
        const VfxForce& force = e.forces[index];
        const bool pushes = force.type == VfxForceType::CurlNoise || force.type == VfxForceType::Vortex || force.type == VfxForceType::Attractor;
        const float param = FloatParam(c, force.strengthParam, NAN) * (pushes ? s.scale : 1.0f);
        if (std::isnan(param)) Evaluate(l.forces[index].strength, 32 + static_cast<int>(index), p, m_strength);
        else std::fill_n(strength, n, param);
        if (multiplier == VfxProperty::Count) return;
        const Value& times = l.Property(multiplier);
        if (times.IsConstant() && times.a == 1.0f) return;
        Evaluate(times, static_cast<int>(multiplier), p, m_factor);
        for (int i = 0; i < n; ++i) strength[i] *= factor[i];
    };

    for (size_t index = 0; index < e.forces.size(); ++index) {
        const VfxForce& force = e.forces[index];
        glm::vec3 center(0.0f);
        const bool placed = VectorParam(c, force.positionParam, center);
        if (!force.enabled && !placed) continue;
        const glm::vec3 vector = force.localAxis ? glm::mat3(s.matrix) * force.vector : force.vector;
        if (!placed && (force.type == VfxForceType::Vortex || force.type == VfxForceType::Attractor || force.type == VfxForceType::Orbit))
            center = glm::vec3(Anchor(force.anchor, c, s, f)[3]);
        const float invRadius = force.radius > 0.0f ? 1.0f / force.radius : 0.0f;

        switch (force.type) {
            case VfxForceType::Gravity: {
                strengthOf(index, VfxProperty::GravityScale);
                const glm::vec3 a = vector * dt;
                for (int i = 0; i < n; ++i) { vx[i] += a.x * strength[i]; vy[i] += a.y * strength[i]; vz[i] += a.z * strength[i]; }
                break;
            }
            case VfxForceType::Wind: {
                strengthOf(index, VfxProperty::Count);
                glm::vec3 air = vector;
                if (force.syncWind) air = Direction(f.world.GetLightingSettings().windDirection, {1, 0, 0}) * glm::length(force.vector);
                if (force.frequency > 0.0f) air *= 1.0f + 0.35f * std::sin(s.elapsed * force.frequency * kTau) + 0.2f * std::sin(s.elapsed * force.frequency * kTau * 2.37f + 1.0f);
                for (int i = 0; i < n; ++i) {
                    const float k = std::min(strength[i] * dt, 1.0f);
                    vx[i] += (air.x - vx[i]) * k; vy[i] += (air.y - vy[i]) * k; vz[i] += (air.z - vz[i]) * k;
                }
                break;
            }
            case VfxForceType::Drag:
                strengthOf(index, VfxProperty::Count);
                for (int i = 0; i < n; ++i) {
                    const float keep = std::exp(-std::max(strength[i], 0.0f) * dt);
                    vx[i] *= keep; vy[i] *= keep; vz[i] *= keep;
                }
                break;
            case VfxForceType::CurlNoise: {
                strengthOf(index, VfxProperty::CurlNoiseStrength);
                const int octaves = std::clamp(force.octaves, 1, 4);
                float amount = dt, frequency = force.frequency;
                for (int octave = 0; octave < octaves; ++octave, amount *= 0.5f, frequency *= 2.0f) {
                    const glm::vec3 scroll(static_cast<float>(octave) * 17.3f, s.elapsed * force.scrollSpeed + static_cast<float>(index) * 31.7f, static_cast<float>(octave) * 9.1f);
                    for (int i = 0; i < n; ++i) {
                        glm::vec3 at(px[i], py[i], pz[i]);
                        if (s.scale != 1.0f) at = s.start + (at - s.start) / s.scale; // The same swirls, only bigger
                        at.z += p.lanes[Seed][i] * 0.5f;
                        const glm::vec3 curl = CurlNoise(at * frequency + scroll) * (strength[i] * amount);
                        vx[i] += curl.x; vy[i] += curl.y; vz[i] += curl.z;
                    }
                }
                break;
            }
            case VfxForceType::Vortex: {
                strengthOf(index, VfxProperty::VortexStrength);
                const glm::vec3 axis = Direction(vector);
                for (int i = 0; i < n; ++i) {
                    glm::vec3 away = glm::vec3(px[i], py[i], pz[i]) - center;
                    away -= axis * glm::dot(away, axis);
                    const float distance = glm::length(away);
                    if (distance < 0.04f * s.scale) continue;
                    away /= distance;
                    const float reach = std::max(0.0f, 1.0f - distance * invRadius) * dt;
                    const glm::vec3 a = (glm::cross(axis, away) * strength[i] - away * force.pull + axis * force.lift) * reach;
                    vx[i] += a.x; vy[i] += a.y; vz[i] += a.z;
                }
                break;
            }
            case VfxForceType::Attractor:
                strengthOf(index, VfxProperty::AttractorStrength);
                for (int i = 0; i < n; ++i) {
                    const glm::vec3 to = center - glm::vec3(px[i], py[i], pz[i]);
                    const float distance = glm::length(to);
                    if (distance < force.killRadius) { age[i] = 1e9f; continue; } // Gone with the next step
                    if (distance < 0.08f * s.scale) continue;
                    const float a = strength[i] * std::max(0.0f, 1.0f - distance * invRadius) * dt / distance;
                    vx[i] += to.x * a; vy[i] += to.y * a; vz[i] += to.z * a;
                }
                break;
            case VfxForceType::Orbit: {
                strengthOf(index, VfxProperty::VortexStrength);
                if (!shifted) for (auto& shift : m_shift) std::fill_n(shift.data(), n, 0.0f);
                shifted = true;
                const glm::vec3 axis = Direction(vector);
                const float approach = 1.0f - std::exp(-std::max(force.pull, 0.0f) * dt);
                for (int i = 0; i < n; ++i) {
                    const glm::vec3 from = glm::vec3(px[i], py[i], pz[i]) - center, along = axis * glm::dot(from, axis), away = from - along;
                    const float distance = glm::length(away);
                    if (distance < 1e-4f) continue;
                    const float angle = glm::radians(strength[i]) * dt, sine = std::sin(angle), cosine = std::cos(angle);
                    const float wanted = force.radius > 0.0f ? glm::mix(distance, force.radius, approach) / distance : 1.0f;
                    const glm::vec3 shift = (away * cosine + glm::cross(axis, away) * sine) * wanted - away + axis * (force.lift * dt);
                    const glm::vec3 velocity(vx[i], vy[i], vz[i]);
                    const glm::vec3 turned = velocity * cosine + glm::cross(axis, velocity) * sine + axis * (glm::dot(axis, velocity) * (1.0f - cosine));
                    m_shift[0][static_cast<size_t>(i)] += shift.x; m_shift[1][static_cast<size_t>(i)] += shift.y; m_shift[2][static_cast<size_t>(i)] += shift.z;
                    vx[i] = turned.x; vy[i] = turned.y; vz[i] = turned.z;
                }
                break;
            }
            case VfxForceType::Collision:
                if (!collision) collision = &force;
                break;
        }
    }

    const Value& drag = l.Property(VfxProperty::Drag);
    if (!drag.IsConstant() || drag.a != 0.0f) {
        Evaluate(drag, static_cast<int>(VfxProperty::Drag), p, m_factor);
        for (int i = 0; i < n; ++i) {
            const float keep = std::exp(-std::max(factor[i], 0.0f) * dt);
            vx[i] *= keep; vy[i] *= keep; vz[i] *= keep;
        }
    }

    float* const speed = m_speed.data();
    Evaluate(l.Property(VfxProperty::VelocityMultiplier), static_cast<int>(VfxProperty::VelocityMultiplier), p, m_speed);
    const Value& turn = l.Property(VfxProperty::RotationSpeed);
    if (!turn.IsConstant() || turn.a != 0.0f) {
        float* const rotation = p.lanes[e.rendererType == VfxRendererType::Sprite && e.facing == VfxFacing::Camera ? RotZ : RotY];
        Evaluate(turn, static_cast<int>(VfxProperty::RotationSpeed), p, m_factor);
        for (int i = 0; i < n; ++i) rotation[i] += glm::radians(factor[i]) * dt;
    }
    for (int axis = 0; axis < 3; ++axis) {
        float *const rotation = p.lanes[static_cast<size_t>(RotX + axis)], *const spin = p.lanes[static_cast<size_t>(SpinX + axis)];
        for (int i = 0; i < n; ++i) rotation[i] += spin[i] * dt;
    }

    if (collision) {
        const float* const stuck = p.lanes[Stuck];
        for (int i = 0; i < n; ++i) { const float keep = 1.0f - stuck[i]; vx[i] *= keep; vy[i] *= keep; vz[i] *= keep; }
        Collide(l, *collision, f, shifted, s.scale);
        return;
    }
    for (int i = 0; i < n; ++i) { px[i] += vx[i] * speed[i] * dt; py[i] += vy[i] * speed[i] * dt; pz[i] += vz[i] * speed[i] * dt; }
    if (shifted) {
        const float *const sx = m_shift[0].data(), *const sy = m_shift[1].data(), *const sz = m_shift[2].data();
        for (int i = 0; i < n; ++i) { px[i] += sx[i]; py[i] += sy[i]; pz[i] += sz[i]; }
    }
}

void Simulator::Measure(Layer& l) {
    const VfxEmitterConfig& e = l.config;
    glm::vec3 low(1e30f), high(-1e30f);
    float margin = 0.0f;
    if (const int n = l.pool.count; n > 0) {
        for (int axis = 0; axis < 3; ++axis) {
            const float* const lane = l.pool.lanes[static_cast<size_t>(PosX + axis)];
            float a = lane[0], b = lane[0];
            for (int i = 1; i < n; ++i) { a = std::min(a, lane[i]); b = std::max(b, lane[i]); }
            low[axis] = a;
            high[axis] = b;
        }
        const float size = std::max(e.sizeMax, e.sizeMin) * l.largest * l.sizeScale;
        margin = size * (e.rendererType == VfxRendererType::Ring ? 1.0f + e.ringHeight : 1.05f);
        if (e.velocityAligned) {
            const float *const vx = l.pool.lanes[VelX], *const vy = l.pool.lanes[VelY], *const vz = l.pool.lanes[VelZ];
            float fastest = 0.0f;
            for (int i = 0; i < n; ++i) fastest = std::max(fastest, vx[i] * vx[i] + vy[i] * vy[i] + vz[i] * vz[i]);
            margin += size * std::sqrt(fastest) * std::abs(e.stretchFactor);
        }
    }
    if (e.rendererType == VfxRendererType::Ribbon) {
        const auto add = [&](const glm::vec3& pos) { low = glm::min(low, pos); high = glm::max(high, pos); };
        for (int k = 0; k < kMaxStrands; ++k) {
            const Strand& strand = l.strands[static_cast<size_t>(k)];
            for (int i = 0; i < strand.count; ++i) add(l.Point(k, i).pos);
            if (strand.count > 0 && strand.open) add(strand.head.pos);
        }
        margin = e.ribbonWidth * l.largest * l.sizeScale;
    } else if (e.rendererType == VfxRendererType::Beam && (l.pool.count > 0 || (e.beamContinuous && l.active))) {
        low = glm::min(l.beamStart, l.beamEnd);
        high = glm::max(l.beamStart, l.beamEnd);
        margin = std::max({e.ribbonWidth, e.sizeMax, 0.0f}) * l.largest * l.sizeScale + std::abs(e.beamArc) + e.beamNoise * 2.0f + e.shapeRadius
               + (e.beamBranches > 0 ? glm::length(l.beamEnd - l.beamStart) * e.beamBranchLength : 0.0f);
    }
    l.hasBounds = low.x <= high.x;
    l.low = low - margin;
    l.high = high + margin;
}

void Simulator::Step(System& s, const VfxSystemComponent& c, entt::entity e, const Frame& f) {
    if (!s.started) {
        s.started = true;
        if (c.prewarm > 0.0f && c.playing) {
            Frame early = f;
            early.dt = 1.0f / 30.0f;
            for (int i = static_cast<int>(std::min(c.prewarm, 20.0f) * 30.0f); i > 0; --i) Advance(s, c, e, early);
        }
    }
    const float speed = SpeedOf(c);
    if (speed == 1.0f) return Advance(s, c, e, f);
    const int parts = std::max(1, static_cast<int>(std::ceil(speed - 0.001f))); // Faster time also needs more steps
    Frame part = f;
    part.dt = f.dt * speed / static_cast<float>(parts);
    for (int left = parts; left > 0; --left) {
        part.share = 1.0f / static_cast<float>(left);
        Advance(s, c, e, part);
    }
}

void Simulator::Advance(System& s, const VfxSystemComponent& c, entt::entity e, const Frame& f) {
    m_entity = e;
    m_events.clear();
    const glm::mat4 before = s.matrix;
    s.matrix = SystemMatrix(c, e, f);
    if (!s.hasMatrix) s.start = glm::vec3(s.matrix[3]);
    else if (f.share < 1.0f) s.matrix = Between(before, s.matrix, f.share);
    const glm::mat4 moved = s.hasMatrix && s.matrix != before ? s.matrix * glm::inverse(before) : glm::mat4(1.0f);
    s.hasMatrix = true;
    s.elapsed += f.dt;

    for (auto& l : s.layers) {
        l->lastOrigin = l->origin;
        l->origin = Anchor(l->config.origin, c, s, f);
        if (!l->hasLastOrigin) l->lastOrigin = l->origin;
        else if (f.share < 1.0f && l->config.origin.kind != VfxAnchorKind::Emitter) l->origin = Between(l->lastOrigin, l->origin, f.share);
        l->hasLastOrigin = true;
        if (l->config.rendererType == VfxRendererType::Beam) {
            l->beamStart = glm::vec3(Anchor(l->config.beamStart, c, s, f)[3]);
            l->beamEnd = glm::vec3(Anchor(l->config.beamEnd, c, s, f)[3]);
        }
        Simulate(s, *l, c, f, moved);
    }

    const bool endless = c.duration <= 0.05f;
    const float from = s.time, to = from + (c.playing ? f.dt : 0.0f);
    if (c.playing && (endless || c.looping || from < c.duration)) {
        if (endless || to < c.duration) {
            for (auto& l : s.layers) Emit(s, *l, c, f, from, to, 0.0f);
            s.time = to;
        } else {
            for (auto& l : s.layers) Emit(s, *l, c, f, from, c.duration, to - c.duration);
            s.time = to;
            if (c.looping) {
                s.time = std::fmod(to, c.duration);
                for (auto& l : s.layers) {
                    std::fill(l->burstsFired.begin(), l->burstsFired.end(), 0);
                    if (l->config.path != VfxPath::None && !Closes(l->config, c.duration)) for (Strand& strand : l->strands) strand.open = false;
                    l->lastOrigin = l->origin;
                    Emit(s, *l, c, f, 0.0f, s.time, 0.0f);
                }
            }
        }
    } else {
        s.time = to;
        for (auto& l : s.layers) {
            l->active = false;
            if (l->config.rendererType == VfxRendererType::Ribbon) Trail(s, *l, f, 0.0f, 0.0f);
        }
    }
    s.emitting = c.playing && (endless || c.looping || s.time < c.duration);
    RunEvents(s, f);

    s.hasBounds = false;
    for (auto& l : s.layers) {
        Measure(*l);
        if (!l->hasBounds) continue;
        s.low = s.hasBounds ? glm::min(s.low, l->low) : l->low;
        s.high = s.hasBounds ? glm::max(s.high, l->high) : l->high;
        s.hasBounds = true;
    }
}

} // namespace velvet::vfx
