#include "engine/vfx/VfxSystem.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_map>

#include <glm/gtc/quaternion.hpp>

#include "engine/core/GraphicsSettings.hpp"
#include "engine/core/Paths.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/project/Project.hpp"
#include "engine/terrain/TerrainData.hpp"
#include "engine/vfx/VfxRender.hpp"
#include "engine/vfx/VfxSerializer.hpp"
#include "engine/vfx/VfxSim.hpp"

namespace velvet {

namespace {

struct Key {
    const World* world;
    entt::entity entity;
    bool operator==(const Key&) const = default;
};
struct KeyHash {
    size_t operator()(const Key& k) const noexcept {
        return std::hash<const void*>{}(k.world) ^ (static_cast<size_t>(k.entity) * 2654435761u + 0x9e3779b9u);
    }
};

struct CachedPreset {
    VfxSystemComponent system;
    std::filesystem::file_time_type modified{};
    std::string file; // Empty for a built-in one
};

constexpr size_t kMaxSpares = 24;

bool TerrainGround(const World& world, float x, float z, float& y, glm::vec3& normal) {
    const entt::entity e = FindTerrain(world);
    if (e == entt::null) return false;
    const auto& reg = world.Registry();
    const TerrainSurface s(reg.get<TerrainComponent>(e), glm::vec3(reg.get<TransformComponent>(e).worldMatrix[3]));
    if (!s || !s.Contains(x, z)) return false;
    y = s.HeightAt(x, z);
    normal = s.NormalAt(x, z);
    return true;
}

} // namespace

struct VfxManager::Impl {
    vfx::Simulator sim;
    vfx::Renderer renderer;
    std::unordered_map<Key, std::unique_ptr<vfx::System>, KeyHash> systems;
    std::vector<std::unique_ptr<vfx::System>> spares; // Memory of finished effects, for the next ones
    std::unordered_map<const World*, glm::vec3> cameras;
    std::unordered_map<std::string, CachedPreset> presets;
    std::vector<vfx::Renderer::Item> items;
    std::vector<entt::entity> finished;

    vfx::System* Find(const World& world, entt::entity e) const {
        const auto it = systems.find(Key{&world, e});
        return it != systems.end() ? it->second.get() : nullptr;
    }

    vfx::System& Get(const World& world, entt::entity e, const VfxSystemComponent& c, AnimationManager* anim) {
        std::unique_ptr<vfx::System>& s = systems[Key{&world, e}];
        if (!s) {
            if (!spares.empty()) { s = std::move(spares.back()); spares.pop_back(); }
            else s = std::make_unique<vfx::System>();
            sim.Prepare(*s, c, anim);
            sim.Reset(*s, c, world.GetUuid(e));
        } else {
            sim.Prepare(*s, c, anim);
        }
        return *s;
    }

    void Retire(std::unique_ptr<vfx::System> s) {
        if (s && spares.size() < kMaxSpares) spares.push_back(std::move(s));
    }

    // Fewer particles far away from the camera
    float SpawnScale(const World& world, const VfxSystemComponent& c, const vfx::System& s) const {
        const auto camera = cameras.find(&world);
        if (camera == cameras.end() || c.lodFar <= c.lodNear || !s.hasMatrix) return 1.0f;
        const float distance = glm::length(glm::vec3(s.matrix[3]) - camera->second);
        return glm::mix(1.0f, std::clamp(c.lodMinRate, 0.0f, 1.0f), std::clamp((distance / std::max(s.scale, 1.0f) - c.lodNear) / (c.lodFar - c.lodNear), 0.0f, 1.0f));
    }

    const VfxSystemComponent* Preset(const std::string& name) {
        std::error_code ec;
        if (const auto it = presets.find(name); it != presets.end()) {
            const CachedPreset& known = it->second;
            if (known.file.empty() || (std::filesystem::last_write_time(PathFromUtf8(known.file), ec) == known.modified && !ec)) return &known.system;
            presets.erase(it);
        }
        CachedPreset preset;
        if (!LoadVfxPresetFile(name, preset.system)) return nullptr;
        const std::string file = ResolveAssetPath(name, AssetKind::VfxPreset);
        if (std::filesystem::is_regular_file(PathFromUtf8(file), ec)) {
            preset.file = file;
            preset.modified = std::filesystem::last_write_time(PathFromUtf8(file), ec);
        }
        return &presets.insert_or_assign(name, std::move(preset)).first->second.system;
    }
};

VfxManager::VfxManager() : m_impl(std::make_unique<Impl>()) {
    m_impl->sim.maxParticles = GraphicsSettings::kMaxParticleLimit;
    m_impl->sim.ground = TerrainGround;
}
VfxManager::~VfxManager() { Shutdown(); }

bool VfxManager::Init() { return m_impl->renderer.Init(); }

void VfxManager::Shutdown() {
    m_impl->renderer.Shutdown();
    m_impl->systems.clear();
    m_impl->spares.clear();
}

void VfxManager::ReloadShaders() { m_impl->renderer.ReloadCustomShaders(); }

void VfxManager::ReloadAsset(const std::string& path) {
    m_impl->renderer.ForgetAsset(path);
    if (!path.empty()) m_impl->sim.ForgetMesh(path);
    m_impl->presets.clear();
}

void VfxManager::ClearAssetCache() {
    m_impl->renderer.ForgetAsset("");
    m_impl->sim.ForgetMesh("");
    m_impl->presets.clear();
}

void VfxManager::SetMaxParticles(int maxParticles) {
    m_impl->sim.maxParticles = std::clamp(maxParticles, 0, GraphicsSettings::kMaxParticleLimit);
}

void VfxManager::SetGroundProvider(GroundProvider provider) { m_impl->sim.ground = std::move(provider); }
void VfxManager::SetFloor(const World& world, float y) { m_impl->sim.floors[&world] = y; }

void VfxManager::ClearWorldRuntime(const World* world) {
    for (auto it = m_impl->systems.begin(); it != m_impl->systems.end();) {
        if (it->first.world != world) { ++it; continue; }
        m_impl->Retire(std::move(it->second));
        it = m_impl->systems.erase(it);
    }
    m_impl->cameras.erase(world);
}

// ------------------------------------------------------------------ controls ---

void VfxManager::Play(World& world, entt::entity e) {
    auto* c = world.IsValid(e) ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr;
    if (!c) return;
    c->playing = true;
    if (vfx::System* s = m_impl->Find(world, e); s && !c->looping && c->duration > 0.05f && s->time >= c->duration) {
        s->time = 0.0f;
        for (auto& l : s->layers) std::fill(l->burstsFired.begin(), l->burstsFired.end(), 0);
    }
}

void VfxManager::Stop(World& world, entt::entity e) {
    if (auto* c = world.IsValid(e) ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr) c->playing = false;
}

void VfxManager::Clear(World& world, entt::entity e) {
    if (vfx::System* s = m_impl->Find(world, e)) s->Clear();
}

void VfxManager::Reset(World& world, entt::entity e) {
    auto* c = world.IsValid(e) ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr;
    if (!c) return;
    c->playing = true;
    if (vfx::System* s = m_impl->Find(world, e)) m_impl->sim.Reset(*s, *c, world.GetUuid(e));
}

void VfxManager::Burst(World& world, entt::entity e, int count, const std::string& emitterName) {
    const auto* c = world.IsValid(e) && count > 0 ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr;
    if (!c) return;
    m_impl->sim.Burst(m_impl->Get(world, e, *c, nullptr), *c, e, {world}, std::min(count, kVfxMaxLayerParticles), emitterName);
}

void VfxManager::SetParam(World& world, entt::entity e, const std::string& name, const VfxParamValue& val) {
    if (!world.IsValid(e) || name.empty()) return;
    if (auto* c = world.Registry().try_get<VfxSystemComponent>(e)) c->params[name] = val;
}

void VfxManager::SetTarget(World& world, entt::entity e, const glm::vec3& position) {
    auto* c = world.IsValid(e) ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr;
    if (!c) return;
    c->hasTarget = true;
    c->target = {VfxAnchorKind::Point, position, 0, {}};
}

void VfxManager::SetTarget(World& world, entt::entity e, entt::entity instance) {
    auto* c = world.IsValid(e) ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr;
    if (!c) return;
    c->hasTarget = instance != entt::null && world.IsValid(instance);
    c->target = c->hasTarget ? VfxAnchor{VfxAnchorKind::Instance, {}, world.GetUuid(instance), {}} : VfxSystemComponent{}.target;
}

bool VfxManager::SetLayerEnabled(World& world, entt::entity e, const std::string& layerName, bool enabled) {
    auto* c = world.IsValid(e) ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr;
    bool found = false;
    if (c) for (VfxEmitterConfig& layer : c->emitters) if (layer.name == layerName) { layer.enabled = enabled; found = true; }
    return found;
}

entt::entity VfxManager::SpawnPreset(World& world, const std::string& pathOrName, const glm::mat4& worldCFrame) {
    const VfxSystemComponent* preset = m_impl->Preset(pathOrName);
    const entt::entity e = world.CreateInstance(ClassType::VfxSystem, "VfxPreset", world.GetWorkspace());
    auto& c = world.Registry().get<VfxSystemComponent>(e);
    c = preset ? *preset : CreateImpactExplosionPreset();
    c.playing = true;
    c.looping = false;
    c.autoDestroy = true;
    world.SetWorldTransform(e, glm::vec3(worldCFrame[3]), glm::normalize(glm::quat_cast(glm::mat3(worldCFrame))));
    world.UpdateTransforms();
    m_impl->Get(world, e, c, nullptr);
    return e;
}

// -------------------------------------------------------------------- frames ---

void VfxManager::Update(World& world, float dt, const PhysicsWorld* physics, AnimationManager* anim) {
    dt = std::clamp(dt, 0.0f, 0.05f);
    for (auto it = m_impl->systems.begin(); it != m_impl->systems.end();) {
        if (it->first.world != &world || (world.IsValid(it->first.entity) && world.Registry().all_of<VfxSystemComponent>(it->first.entity))) { ++it; continue; }
        m_impl->Retire(std::move(it->second));
        it = m_impl->systems.erase(it);
    }
    m_impl->sim.liveParticles = 0;
    for (const auto& [key, s] : m_impl->systems) if (key.world == &world) m_impl->sim.liveParticles += s->Particles();

    m_impl->finished.clear();
    for (const auto [e, c] : world.Registry().view<VfxSystemComponent>().each()) {
        if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
        vfx::System& s = m_impl->Get(world, e, c, anim);
        m_impl->sim.Step(s, c, e, {world, physics, anim, dt, m_impl->SpawnScale(world, c, s)});
        s.fixedSteps = -1;
        // Only in a running game: in the editor this would delete the user's work
        if (c.autoDestroy && physics && !s.emitting && s.Particles() == 0 && s.TrailPoints() == 0) m_impl->finished.push_back(e);
    }
    for (const entt::entity e : m_impl->finished) {
        const auto it = m_impl->systems.find(Key{&world, e});
        m_impl->Retire(std::move(it->second));
        m_impl->systems.erase(it);
        world.DestroyEntity(e);
    }
}

void VfxManager::Simulate(World& world, entt::entity e, float seconds, const PhysicsWorld* physics, AnimationManager* anim) {
    const auto* c = world.IsValid(e) ? world.Registry().try_get<VfxSystemComponent>(e) : nullptr;
    if (!c) return;
    vfx::System& s = m_impl->Get(world, e, *c, anim);
    const int target = static_cast<int>(std::lround(std::max(seconds, 0.0f) / vfx::kFixedStep));
    if (s.fixedSteps < 0 || s.fixedSteps > target) m_impl->sim.Reset(s, *c, world.GetUuid(e));
    m_impl->sim.liveParticles = s.Particles();
    while (s.fixedSteps < target) {
        m_impl->sim.Step(s, *c, e, {world, physics, anim, vfx::kFixedStep, 1.0f});
        ++s.fixedSteps;
        m_impl->sim.liveParticles = s.Particles();
    }
}

void VfxManager::Render(World& world, const glm::mat4& view, const glm::mat4& projection, const glm::vec3& cameraPos, GLuint sceneDepthCopyTex,
                        int viewportW, int viewportH, float elapsedTime, AnimationManager* anim, GLuint sceneColorCopyTex) {
    m_impl->cameras[&world] = cameraPos;
    if (!m_impl->renderer.IsReady()) return;
    m_impl->items.clear();
    for (const auto [e, c] : world.Registry().view<VfxSystemComponent>().each()) {
        const vfx::System* s = m_impl->Find(world, e);
        if (!s || s->layers.size() != c.emitters.size() || !world.IsDescendantOf(e, world.GetWorkspace())) continue;
        m_impl->renderer.Prepare(c);
        m_impl->items.push_back({s, &c});
    }
    if (m_impl->items.empty()) return;
    m_impl->renderer.Draw({world, view, projection, cameraPos, sceneDepthCopyTex, sceneColorCopyTex, viewportW, viewportH, elapsedTime}, m_impl->items, m_impl->sim, anim);
}

int VfxManager::GetTotalActiveParticles(const World& world, entt::entity e) const {
    const vfx::System* s = m_impl->Find(world, e);
    return s ? s->Particles() : 0;
}

int VfxManager::GetLayerParticles(const World& world, entt::entity e, int layer) const {
    const vfx::System* s = m_impl->Find(world, e);
    if (!s || layer < 0 || layer >= static_cast<int>(s->layers.size())) return 0;
    const vfx::Layer& l = *s->layers[static_cast<size_t>(layer)];
    int n = l.pool.count;
    for (const vfx::Strand& strand : l.strands) n += strand.count;
    return n;
}

bool VfxManager::GetBounds(const World& world, entt::entity e, glm::vec3& low, glm::vec3& high) const {
    const vfx::System* s = m_impl->Find(world, e);
    if (!s || !s->hasBounds) return false;
    low = s->low;
    high = s->high;
    return true;
}

float VfxManager::GetTime(const World& world, entt::entity e) const {
    const vfx::System* s = m_impl->Find(world, e);
    return s ? s->time : 0.0f;
}

} // namespace velvet
