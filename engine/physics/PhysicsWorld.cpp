#include "engine/physics/PhysicsWorld.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

// <Jolt/Jolt.h> must always be included before any other Jolt header.
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Log.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

std::mutex g_joltInitMutex;
bool g_joltInitialized = false;

void JoltTraceImpl(const char* fmt, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    Logger::Info(std::string("[Jolt] ") + buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool JoltAssertFailedImpl(const char* expr, const char* msg, const char* file, JPH::uint line) {
    char buffer[1024];
    std::snprintf(buffer, sizeof(buffer), "[Jolt Assert] %s:%u (%s) %s",
                  file, static_cast<unsigned>(line), expr, msg ? msg : "");
    Logger::Error(buffer);
    return true;
}
#endif

void EnsureJoltGlobalInit() {
    std::lock_guard<std::mutex> lock(g_joltInitMutex);
    if (g_joltInitialized) return;

    JPH::RegisterDefaultAllocator();
    JPH::Trace = JoltTraceImpl;
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = JoltAssertFailedImpl;
#endif
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    g_joltInitialized = true;
}

inline JPH::Vec3 ToJolt(const glm::vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
inline JPH::RVec3 ToJoltR(const glm::vec3& v) { return JPH::RVec3(v.x, v.y, v.z); }
inline JPH::Quat ToJolt(const glm::quat& q) {
    glm::quat n = glm::normalize(q);
    return JPH::Quat(n.x, n.y, n.z, n.w).Normalized();
}

inline glm::vec3 FromJolt(const JPH::Vec3& v) { return glm::vec3(v.GetX(), v.GetY(), v.GetZ()); }
inline glm::vec3 FromJoltR(const JPH::RVec3& v) {
    return glm::vec3(static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ()));
}
inline glm::quat FromJolt(const JPH::Quat& q) {
    return glm::normalize(glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()));
}

inline uint64_t EntityToUserData(entt::entity e) {
    return static_cast<uint64_t>(static_cast<uint32_t>(e));
}
inline entt::entity UserDataToEntity(uint64_t userData) {
    return static_cast<entt::entity>(static_cast<uint32_t>(userData));
}

namespace Layers {
    static constexpr JPH::ObjectLayer NON_MOVING = 0;
    static constexpr JPH::ObjectLayer MOVING     = 1;
    static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
}

namespace BroadPhaseLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
    static constexpr JPH::BroadPhaseLayer MOVING(1);
    static constexpr JPH::uint NUM_LAYERS = 2;
}

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inA, JPH::ObjectLayer inB) const override {
        switch (inA) {
            case Layers::NON_MOVING: return inB == Layers::MOVING;
            case Layers::MOVING:     return true;
            default:                 return false;
        }
    }
};

class BroadPhaseLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BroadPhaseLayerInterfaceImpl() {
        m_map[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        m_map[Layers::MOVING]     = BroadPhaseLayers::MOVING;
    }

    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return m_map[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer)) {
            case 0:  return "NON_MOVING";
            case 1:  return "MOVING";
            default: return "UNKNOWN";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer m_map[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
            case Layers::NON_MOVING: return inLayer2 == BroadPhaseLayers::MOVING;
            case Layers::MOVING:     return true;
            default:                 return false;
        }
    }
};

class SolidOnlyBodyFilter final : public JPH::BodyFilter {
public:
    bool ShouldCollideLocked(const JPH::Body& inBody) const override {
        return !inBody.IsSensor();
    }
};

class SpatialQueryBodyFilter final : public JPH::BodyFilter {
public:
    SpatialQueryBodyFilter(const World& world, const SpatialFilter* filter, bool defaultRespectCanCollide, bool partsOnly = false)
        : m_world(world)
        , m_partsOnly(partsOnly)
        , m_hasFilter(filter != nullptr)
        , m_filterType(filter ? filter->filterType : SpatialFilterType::Exclude)
        , m_respectCanCollide(filter ? filter->respectCanCollide : defaultRespectCanCollide) {
        if (filter && !filter->instances.empty()) {
            auto& entities = m_entities.emplace();
            entities.reserve(filter->instances.size() * 2);
            for (entt::entity root : filter->instances) {
                if (!world.IsValid(root)) continue;
                entities.insert(root);
                for (entt::entity d : world.GetDescendants(root)) {
                    entities.insert(d);
                }
            }
        }
    }

    bool ShouldCollideLocked(const JPH::Body& inBody) const override {
        if (m_respectCanCollide && inBody.IsSensor()) return false;
        const entt::entity e = UserDataToEntity(inBody.GetUserData());
        if (!m_world.IsValid(e)) return false;
        if (m_partsOnly && m_world.Registry().all_of<TerrainComponent>(e)) return false;
        if (!m_hasFilter) return true;

        const bool inSet = m_entities && m_entities->contains(e);
        if (m_filterType == SpatialFilterType::Exclude) {
            return !inSet;
        }
        return inSet;
    }

private:
    const World&                      m_world;
    bool                              m_partsOnly;
    bool                              m_hasFilter;
    SpatialFilterType                 m_filterType;
    bool                              m_respectCanCollide;
    std::optional<std::unordered_set<entt::entity>> m_entities; // Even an empty set allocates, and particles cast many rays
};

class QueuedContactListener final : public JPH::ContactListener {
public:
    void OnContactAdded(
        const JPH::Body& inBody1,
        const JPH::Body& inBody2,
        const JPH::ContactManifold& /*inManifold*/,
        JPH::ContactSettings& /*ioSettings*/
    ) override {
        entt::entity a = UserDataToEntity(inBody1.GetUserData());
        entt::entity b = UserDataToEntity(inBody2.GetUserData());
        if (a == b) return;

        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push_back(TouchEvent{a, b});
    }

    std::vector<TouchEvent> Drain() {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::vector<TouchEvent> out;
        out.swap(m_queue);
        return out;
    }

    void Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.clear();
    }

private:
    std::mutex m_mutex;
    std::vector<TouchEvent> m_queue;
};

} // namespace

struct PhysicsWorld::Impl {
    static constexpr float kFixedDt = 1.0f / 60.0f;
    static constexpr float kMaxFrameDt = 0.05f;
    static constexpr int   kMaxSubSteps = 4;

    BroadPhaseLayerInterfaceImpl broadPhaseInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objPairFilter;
    QueuedContactListener contactListener;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physicsSystem;

    std::unordered_map<entt::entity, JPH::BodyID> entityToBody;
    MeshColliderProvider meshProvider;

    // The collider of the Terrain and what it was built from
    struct TerrainBody {
        entt::entity entity = entt::null;
        JPH::BodyID body;
        uint64_t heights = 0;
        float worldSize = 0.0f, maxHeight = 0.0f;
        glm::vec3 position{0.0f};
    } terrain;

    glm::vec3 gravity{0.0f, -19.62f, 0.0f};
    float accumulator = 0.0f;
    bool running = false;

    JPH::ShapeRefC BuildShapeForEntity(const World& world, entt::entity entity) const {
        const auto& tr = world.Registry().get<TransformComponent>(entity);
        glm::vec3 safeSize = glm::max(tr.size, glm::vec3(0.05f));

        if (meshProvider) {
            MeshColliderData meshData;
            if (meshProvider(world, entity, meshData)) {
                if (meshData.localVertices.size() >= 4) {
                    const size_t total = meshData.localVertices.size();
                    const size_t stride = std::max<size_t>(1, total / 256);
                    JPH::Array<JPH::Vec3> pts;
                    pts.reserve(std::min<size_t>(total, 256));
                    for (size_t i = 0; i < total; i += stride) {
                        pts.push_back(ToJolt(meshData.localVertices[i] * safeSize));
                    }
                    JPH::ConvexHullShapeSettings hullSettings(pts, JPH::cDefaultConvexRadius);
                    auto res = hullSettings.Create();
                    if (res.IsValid()) {
                        return res.Get();
                    }
                }

                glm::vec3 halfExtents = glm::max(meshData.localAabbHalfExtents * safeSize, glm::vec3(0.025f));
                float minExtent = std::min({halfExtents.x, halfExtents.y, halfExtents.z});
                float radius = std::min(JPH::cDefaultConvexRadius, minExtent * 0.25f);
                JPH::BoxShapeSettings boxSettings(ToJolt(halfExtents), radius);
                auto boxRes = boxSettings.Create();
                if (boxRes.IsValid()) {
                    glm::vec3 scaledCenter = meshData.localAabbCenter * safeSize;
                    if (glm::length(scaledCenter) > 1e-4f) {
                        JPH::RotatedTranslatedShapeSettings offset(
                            ToJolt(scaledCenter), JPH::Quat::sIdentity(), boxRes.Get()
                        );
                        auto offRes = offset.Create();
                        if (offRes.IsValid()) return offRes.Get();
                    }
                    return boxRes.Get();
                }
            }
        }

        glm::vec3 halfExtents = glm::max(safeSize * 0.5f, glm::vec3(0.025f));
        float minExtent = std::min({halfExtents.x, halfExtents.y, halfExtents.z});
        float radius = std::min(JPH::cDefaultConvexRadius, minExtent * 0.25f);
        JPH::BoxShapeSettings boxSettings(ToJolt(halfExtents), radius);
        return boxSettings.Create().Get();
    }

    void CreateBodyForEntity(World& world, entt::entity entity) {
        if (!running || !physicsSystem || !world.IsValid(entity)) return;
        if (entityToBody.contains(entity)) return;

        auto& reg = world.Registry();
        if (!reg.all_of<TransformComponent, PhysicsBodyComponent>(entity)) return;
        if (!world.IsDescendantOf(entity, world.GetWorkspace())) return;

        const auto& phys = reg.get<PhysicsBodyComponent>(entity);
        glm::mat4 wm = world.GetWorldMatrix(entity);
        glm::vec3 worldPos = glm::vec3(wm[3]);
        glm::quat worldRot = glm::normalize(glm::quat_cast(glm::mat3(wm)));

        JPH::ShapeRefC shape = BuildShapeForEntity(world, entity);
        if (!shape) return;

        JPH::EMotionType motionType = phys.anchored ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic;
        JPH::ObjectLayer layer = phys.anchored ? Layers::NON_MOVING : Layers::MOVING;

        JPH::BodyCreationSettings bcs(shape.GetPtr(), ToJoltR(worldPos), ToJolt(worldRot), motionType, layer);
        bcs.mAllowDynamicOrKinematic = true;
        bcs.mIsSensor = !phys.canCollide;
        bcs.mFriction = std::max(0.0f, phys.friction);
        bcs.mRestitution = std::clamp(phys.restitution, 0.0f, 1.0f);
        bcs.mUserData = EntityToUserData(entity);
        // Terrain is a surface without thickness: small, fast Parts would skip through it between two steps
        if (terrain.entity != entt::null) bcs.mMotionQuality = JPH::EMotionQuality::LinearCast;
        if (!phys.anchored) {
            bcs.mLinearVelocity = ToJolt(phys.linearVelocity);
            bcs.mAngularVelocity = ToJolt(phys.angularVelocity);
        }

        JPH::BodyInterface& bi = physicsSystem->GetBodyInterface();
        JPH::EActivation activation = phys.anchored ? JPH::EActivation::DontActivate : JPH::EActivation::Activate;
        JPH::BodyID id = bi.CreateAndAddBody(bcs, activation);
        if (!id.IsInvalid()) {
            entityToBody[entity] = id;
        }
    }

    void RemoveBodyForEntity(entt::entity entity) {
        if (!physicsSystem) return;
        auto it = entityToBody.find(entity);
        if (it == entityToBody.end()) return;

        JPH::BodyInterface& bi = physicsSystem->GetBodyInterface();
        JPH::BodyID id = it->second;
        if (bi.IsAdded(id)) {
            bi.RemoveBody(id);
        }
        bi.DestroyBody(id);
        entityToBody.erase(it);
    }

    static JPH::ShapeRefC BuildTerrainShape(const TerrainSurface& surface) {
        // Jolt stores 8 bits per height, relative to the range of each block of 2x2 cells. With 513
        // samples those blocks are small enough to stay within a few millimeters; a 257 grid is
        // subdivided, which keeps its exact surface. Jolt pads the odd count with empty samples.
        // Only blocks on steep cliffs span so much height that it would show: those become a mesh.
        constexpr int kSamples = 513, kBlock = 2;
        constexpr float kMaxBlockRange = 4.0f; // Times 1/510 is the largest error
        const TerrainGrid& grid = *surface.grid;
        const int step = (kSamples - 1) / (grid.Resolution() - 1);
        JPH::HeightFieldShapeSettings settings;
        settings.mSampleCount = kSamples;
        settings.mBlockSize = kBlock;
        settings.mBitsPerSample = 8;
        settings.mOffset = JPH::Vec3(-surface.size * 0.5f, 0.0f, -surface.size * 0.5f);
        const float cell = surface.size / static_cast<float>(kSamples - 1);
        settings.mScale = JPH::Vec3(cell, surface.heightStep, cell);
        settings.mHeightSamples.resize(static_cast<size_t>(kSamples) * kSamples);
        for (int z = 0; z < kSamples; ++z) {
            for (int x = 0; x < kSamples; ++x) {
                // Halfway points lie on an edge of the drawn triangles: a side of the cell or its diagonal
                const int x0 = x / step, z0 = z / step, x1 = x0 + (x % step != 0), z1 = z0 + (z % step != 0);
                settings.mHeightSamples[static_cast<size_t>(z) * kSamples + x] = 0.5f * (static_cast<float>(grid.Height(x0, z0)) + static_cast<float>(grid.Height(x1, z1)));
            }
        }

        std::vector<uint8_t> steep(settings.mHeightSamples.size(), 0);
        const auto at = [](int x, int z) { return static_cast<size_t>(z) * kSamples + x; };
        bool anySteep = false;
        for (int bz = 0; bz < kSamples; bz += kBlock) {
            for (int bx = 0; bx < kSamples; bx += kBlock) {
                const int x1 = std::min(bx + kBlock, kSamples - 1), z1 = std::min(bz + kBlock, kSamples - 1);
                float low = FLT_MAX, high = -FLT_MAX;
                for (int z = bz; z <= z1; ++z) for (int x = bx; x <= x1; ++x) {
                    low = std::min(low, settings.mHeightSamples[at(x, z)]);
                    high = std::max(high, settings.mHeightSamples[at(x, z)]);
                }
                if ((high - low) * surface.heightStep <= kMaxBlockRange) continue;
                anySteep = true;
                for (int z = bz; z <= z1; ++z) for (int x = bx; x <= x1; ++x) steep[at(x, z)] = 1;
            }
        }

        const auto finish = [](const JPH::ShapeSettings::ShapeResult& result) -> JPH::ShapeRefC {
            if (result.IsValid()) return result.Get();
            Logger::Error(std::string("Could not build the Terrain collider: ") + (result.HasError() ? result.GetError().c_str() : ""));
            return nullptr;
        };
        if (!anySteep) return finish(settings.Create());

        // A triangle leaves the height field with any of its corners
        JPH::VertexList vertices;
        JPH::IndexedTriangleList triangles;
        std::vector<int> vertexOf(steep.size(), -1);
        const auto vertex = [&](int x, int z) {
            int& index = vertexOf[at(x, z)];
            if (index < 0) {
                index = static_cast<int>(vertices.size());
                vertices.push_back(JPH::Float3(settings.mOffset.GetX() + static_cast<float>(x) * cell, settings.mHeightSamples[at(x, z)] * surface.heightStep, settings.mOffset.GetZ() + static_cast<float>(z) * cell));
            }
            return static_cast<JPH::uint32>(index);
        };
        for (int z = 0; z + 1 < kSamples; ++z) {
            for (int x = 0; x + 1 < kSamples; ++x) {
                const bool diagonal = steep[at(x, z)] || steep[at(x + 1, z + 1)];
                if (diagonal || steep[at(x, z + 1)]) triangles.push_back(JPH::IndexedTriangle(vertex(x, z), vertex(x, z + 1), vertex(x + 1, z + 1)));
                if (diagonal || steep[at(x + 1, z)]) triangles.push_back(JPH::IndexedTriangle(vertex(x, z), vertex(x + 1, z + 1), vertex(x + 1, z)));
            }
        }
        bool anyFlat = false;
        for (size_t i = 0; i < steep.size(); ++i) {
            if (steep[i]) settings.mHeightSamples[i] = JPH::HeightFieldShapeConstants::cNoCollisionValue;
            else anyFlat = true;
        }
        const JPH::ShapeRefC cliffs = finish(JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)).Create());
        if (!cliffs || !anyFlat) return cliffs;
        const JPH::ShapeRefC ground = finish(settings.Create());
        if (!ground) return nullptr;
        JPH::StaticCompoundShapeSettings both;
        both.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), ground.GetPtr());
        both.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), cliffs.GetPtr());
        return finish(both.Create());
    }

    void RemoveTerrain() {
        if (terrain.entity == entt::null || !physicsSystem) { terrain = {}; return; }
        JPH::BodyInterface& bi = physicsSystem->GetBodyInterface();
        const JPH::AABox area = bi.GetTransformedShape(terrain.body).GetWorldSpaceBounds();
        bi.RemoveBody(terrain.body);
        bi.DestroyBody(terrain.body);
        bi.ActivateBodiesInAABox(area, {}, {}); // What rested on it falls
        terrain = {};
    }

    // Builds, moves or removes the collider when the Terrain is not the one it was made for
    void SyncTerrain(World& world) {
        if (!running || !physicsSystem) return;
        const entt::entity entity = FindTerrain(world);
        const TerrainComponent* component = entity != entt::null ? &world.Registry().get<TerrainComponent>(entity) : nullptr;
        if (!component || !component->grid) { RemoveTerrain(); return; }

        TerrainBody now;
        now.entity = entity;
        now.heights = component->grid->HeightVersion();
        now.worldSize = component->worldSize;
        now.maxHeight = component->maxHeight;
        now.position = glm::vec3(world.GetWorldMatrix(entity)[3]);
        const bool sameShape = terrain.entity == entity && terrain.heights == now.heights && terrain.worldSize == now.worldSize && terrain.maxHeight == now.maxHeight;
        if (sameShape && terrain.position == now.position) return;

        JPH::BodyInterface& bi = physicsSystem->GetBodyInterface();
        if (sameShape) {
            now.body = terrain.body;
            const JPH::AABox before = bi.GetTransformedShape(now.body).GetWorldSpaceBounds();
            bi.SetPosition(now.body, ToJoltR(now.position), JPH::EActivation::DontActivate);
            bi.ActivateBodiesInAABox(before, {}, {});
        } else {
            RemoveTerrain();
            const JPH::ShapeRefC shape = BuildTerrainShape(TerrainSurface(*component, now.position));
            if (!shape) return;
            JPH::BodyCreationSettings bcs(shape.GetPtr(), ToJoltR(now.position), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING);
            bcs.mFriction = PhysicsBodyComponent{}.friction;
            bcs.mRestitution = PhysicsBodyComponent{}.restitution;
            bcs.mUserData = EntityToUserData(entity);
            now.body = bi.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
            if (now.body.IsInvalid()) return;
            for (const auto& [part, body] : entityToBody) bi.SetMotionQuality(body, JPH::EMotionQuality::LinearCast);
        }
        terrain = now;
        bi.ActivateBodiesInAABox(bi.GetTransformedShape(terrain.body).GetWorldSpaceBounds(), {}, {});
    }

    void ReconcileEntities(World& world) {
        SyncTerrain(world);
        std::vector<entt::entity> toRemove;
        for (const auto& [ent, bodyId] : entityToBody) {
            if (!world.IsValid(ent) ||
                !world.Registry().all_of<TransformComponent, PhysicsBodyComponent>(ent) ||
                !world.IsDescendantOf(ent, world.GetWorkspace()))
            {
                toRemove.push_back(ent);
            }
        }
        for (entt::entity ent : toRemove) {
            RemoveBodyForEntity(ent);
        }

        auto view = world.Registry().view<TransformComponent, PhysicsBodyComponent>();
        for (entt::entity ent : view) {
            if (!entityToBody.contains(ent) && world.IsDescendantOf(ent, world.GetWorkspace())) {
                CreateBodyForEntity(world, ent);
            }
        }
    }
};

PhysicsWorld::PhysicsWorld()
    : m_impl(std::make_unique<Impl>())
{
    EnsureJoltGlobalInit();
}

PhysicsWorld::~PhysicsWorld() {
    Stop();
}

void PhysicsWorld::ShutdownGlobal() {
    std::lock_guard<std::mutex> lock(g_joltInitMutex);
    if (!g_joltInitialized) return;
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    g_joltInitialized = false;
}

void PhysicsWorld::SetMeshColliderProvider(MeshColliderProvider provider) {
    m_impl->meshProvider = std::move(provider);
}

void PhysicsWorld::Start(World& world) {
    Stop();
    EnsureJoltGlobalInit();

    if (!m_impl->tempAllocator) {
        m_impl->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(4 * 1024 * 1024);
    }
    if (!m_impl->jobSystem) {
        int hwThreads = static_cast<int>(std::thread::hardware_concurrency());
        int workerCount = std::clamp(hwThreads - 1, 1, 4);
        m_impl->jobSystem = std::make_unique<JPH::JobSystemThreadPool>(
            JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workerCount
        );
    }

    constexpr JPH::uint kMaxBodies = 4096;
    constexpr JPH::uint kNumBodyMutexes = 0;
    constexpr JPH::uint kMaxBodyPairs = 4096;
    constexpr JPH::uint kMaxContactConstraints = 4096;

    m_impl->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    m_impl->physicsSystem->Init(
        kMaxBodies,
        kNumBodyMutexes,
        kMaxBodyPairs,
        kMaxContactConstraints,
        m_impl->broadPhaseInterface,
        m_impl->objVsBpFilter,
        m_impl->objPairFilter
    );
    m_impl->physicsSystem->SetGravity(ToJolt(m_impl->gravity));
    m_impl->physicsSystem->SetContactListener(&m_impl->contactListener);
    m_impl->contactListener.Clear();

    m_impl->accumulator = 0.0f;
    m_impl->running = true;

    world.UpdateTransforms();
    m_impl->SyncTerrain(world);
    auto view = world.Registry().view<TransformComponent, PhysicsBodyComponent>();
    for (entt::entity e : view) {
        m_impl->CreateBodyForEntity(world, e);
    }

    m_impl->physicsSystem->OptimizeBroadPhase();
}

void PhysicsWorld::Stop() {
    if (!m_impl) return;
    m_impl->running = false;
    m_impl->accumulator = 0.0f;
    m_impl->contactListener.Clear();

    if (m_impl->physicsSystem) {
        JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
        m_impl->RemoveTerrain();
        for (const auto& [ent, id] : m_impl->entityToBody) {
            if (bi.IsAdded(id)) {
                bi.RemoveBody(id);
            }
            bi.DestroyBody(id);
        }
        m_impl->entityToBody.clear();
        m_impl->physicsSystem.reset();
    } else {
        m_impl->entityToBody.clear();
    }
}

bool PhysicsWorld::IsRunning() const {
    return m_impl && m_impl->running;
}

void PhysicsWorld::Update(World& world, float frameDt) {
    if (!m_impl->running || !m_impl->physicsSystem) return;

    m_impl->ReconcileEntities(world);

    float clampedDt = std::clamp(frameDt, 0.0f, Impl::kMaxFrameDt);
    m_impl->accumulator += clampedDt;

    int steps = 0;
    while (m_impl->accumulator >= Impl::kFixedDt && steps < Impl::kMaxSubSteps) {
        m_impl->physicsSystem->Update(
            Impl::kFixedDt,
            1,
            m_impl->tempAllocator.get(),
            m_impl->jobSystem.get()
        );
        m_impl->accumulator -= Impl::kFixedDt;
        ++steps;
    }
    if (steps == Impl::kMaxSubSteps && m_impl->accumulator > Impl::kFixedDt) {
        m_impl->accumulator = 0.0f;
    }

    if (steps == 0) return;

    JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
    auto& reg = world.Registry();

    for (const auto& [ent, bodyId] : m_impl->entityToBody) {
        if (!world.IsValid(ent)) continue;
        auto* phys = reg.try_get<PhysicsBodyComponent>(ent);
        if (!phys || phys->anchored) continue;

        if (!bi.IsActive(bodyId)) {
            phys->linearVelocity = glm::vec3(0.0f);
            phys->angularVelocity = glm::vec3(0.0f);
            continue;
        }

        JPH::RVec3 pos;
        JPH::Quat rot;
        bi.GetPositionAndRotation(bodyId, pos, rot);
        world.SetWorldTransform(ent, FromJoltR(pos), FromJolt(rot));

        phys->linearVelocity = FromJolt(bi.GetLinearVelocity(bodyId));
        phys->angularVelocity = FromJolt(bi.GetAngularVelocity(bodyId));
    }

    world.UpdateTransforms();
}

std::vector<TouchEvent> PhysicsWorld::ConsumeTouchEvents() {
    if (!m_impl) return {};
    return m_impl->contactListener.Drain();
}

void PhysicsWorld::SyncEntityHierarchy(World& world, entt::entity entity) {
    if (!m_impl->running || !world.IsValid(entity)) return;
    if (world.Registry().all_of<TerrainComponent>(entity)) m_impl->SyncTerrain(world);

    bool inWorkspace = world.IsDescendantOf(entity, world.GetWorkspace());
    if (inWorkspace) {
        if (world.Registry().all_of<TransformComponent, PhysicsBodyComponent>(entity)) {
            if (!m_impl->entityToBody.contains(entity)) {
                m_impl->CreateBodyForEntity(world, entity);
            } else {
                SyncEntityTransform(world, entity, false);
            }
        }
    } else {
        m_impl->RemoveBodyForEntity(entity);
    }

    for (entt::entity child : world.GetChildren(entity)) {
        SyncEntityHierarchy(world, child);
    }
}

void PhysicsWorld::SyncEntityTransform(World& world, entt::entity entity, bool sizeChanged) {
    if (!m_impl->running || !m_impl->physicsSystem || !world.IsValid(entity)) return;
    if (world.Registry().all_of<TerrainComponent>(entity)) {
        m_impl->SyncTerrain(world);
        for (entt::entity child : world.GetChildren(entity)) SyncEntityTransform(world, child, false);
        return;
    }

    auto it = m_impl->entityToBody.find(entity);
    if (it == m_impl->entityToBody.end()) {
        m_impl->CreateBodyForEntity(world, entity);
        return;
    }

    JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
    JPH::BodyID id = it->second;

    if (sizeChanged) {
        JPH::ShapeRefC newShape = m_impl->BuildShapeForEntity(world, entity);
        if (newShape) {
            bi.SetShape(id, newShape.GetPtr(), true, JPH::EActivation::Activate);
        }
    }

    glm::mat4 wm = world.GetWorldMatrix(entity);
    glm::vec3 worldPos = glm::vec3(wm[3]);
    glm::quat worldRot = glm::normalize(glm::quat_cast(glm::mat3(wm)));
    bi.SetPositionAndRotation(id, ToJoltR(worldPos), ToJolt(worldRot), JPH::EActivation::Activate);

    for (entt::entity child : world.GetChildren(entity)) {
        SyncEntityTransform(world, child, false);
    }
}

void PhysicsWorld::SyncEntityPhysicsProps(World& world, entt::entity entity) {
    if (!m_impl->running || !m_impl->physicsSystem || !world.IsValid(entity)) return;
    auto* phys = world.Registry().try_get<PhysicsBodyComponent>(entity);
    if (!phys) return;

    auto it = m_impl->entityToBody.find(entity);
    if (it == m_impl->entityToBody.end()) {
        m_impl->CreateBodyForEntity(world, entity);
        return;
    }

    JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
    JPH::BodyID id = it->second;

    JPH::EMotionType targetMotion = phys->anchored ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic;
    JPH::ObjectLayer targetLayer = phys->anchored ? Layers::NON_MOVING : Layers::MOVING;

    if (bi.GetMotionType(id) != targetMotion) {
        if (targetMotion == JPH::EMotionType::Static) {
            bi.SetLinearAndAngularVelocity(id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
            bi.SetMotionType(id, JPH::EMotionType::Static, JPH::EActivation::DontActivate);
            bi.SetObjectLayer(id, targetLayer);
        } else {
            bi.SetMotionType(id, JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
            bi.SetObjectLayer(id, targetLayer);
        }
    }

    {
        JPH::BodyLockWrite lock(m_impl->physicsSystem->GetBodyLockInterface(), id);
        if (lock.Succeeded()) {
            lock.GetBody().SetIsSensor(!phys->canCollide);
        }
    }

    bi.SetFriction(id, std::max(0.0f, phys->friction));
    bi.SetRestitution(id, std::clamp(phys->restitution, 0.0f, 1.0f));

    if (!phys->anchored) {
        bi.SetLinearVelocity(id, ToJolt(phys->linearVelocity));
        bi.SetAngularVelocity(id, ToJolt(phys->angularVelocity));
    }
}

void PhysicsWorld::SyncEntityDestroyed(entt::entity entity) {
    if (!m_impl) return;
    if (entity != entt::null && entity == m_impl->terrain.entity) m_impl->RemoveTerrain();
    m_impl->RemoveBodyForEntity(entity);
}

void PhysicsWorld::ApplyImpulse(World& world, entt::entity entity, const glm::vec3& impulse) {
    if (!m_impl->running || !m_impl->physicsSystem || !world.IsValid(entity)) return;
    auto* phys = world.Registry().try_get<PhysicsBodyComponent>(entity);
    if (!phys || phys->anchored) return;

    auto it = m_impl->entityToBody.find(entity);
    if (it == m_impl->entityToBody.end()) return;

    JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
    bi.AddImpulse(it->second, ToJolt(impulse));
    phys->linearVelocity = FromJolt(bi.GetLinearVelocity(it->second));
}

std::optional<RaycastHit> PhysicsWorld::Raycast(
    const World& world,
    const glm::vec3& origin,
    const glm::vec3& direction,
    const SpatialFilter* filter
) const {
    if (!m_impl->running || !m_impl->physicsSystem) return std::nullopt;

    const float rayLen = glm::length(direction);
    if (rayLen < 1e-6f) return std::nullopt;

    JPH::RRayCast ray{ ToJoltR(origin), ToJolt(direction) };
    JPH::RayCastResult hit;
    SpatialQueryBodyFilter bodyFilter(world, filter, true);

    if (!m_impl->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hit, {}, {}, bodyFilter)) {
        return std::nullopt;
    }

    JPH::BodyLockRead lock(m_impl->physicsSystem->GetBodyLockInterface(), hit.mBodyID);
    if (!lock.Succeeded()) {
        return std::nullopt;
    }

    const JPH::Body& body = lock.GetBody();
    const entt::entity hitEntity = UserDataToEntity(body.GetUserData());
    if (!world.IsValid(hitEntity)) {
        return std::nullopt;
    }

    const JPH::RVec3 hitPos = ray.GetPointOnRay(hit.mFraction);
    const JPH::Vec3 hitNormal = body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, hitPos);

    RaycastHit result;
    result.entity = hitEntity;
    result.position = FromJoltR(hitPos);
    result.normal = glm::normalize(FromJolt(hitNormal));
    result.distance = hit.mFraction * rayLen;
    if (hitEntity == m_impl->terrain.entity) {
        // Exactly the point that is drawn and that GetHeightAt returns
        const TerrainSurface surface(world.Registry().get<TerrainComponent>(hitEntity), m_impl->terrain.position);
        const float start = std::max(0.0f, result.distance - 1.0f);
        const glm::vec3 unit = direction / rayLen;
        if (const auto exact = surface.Raycast(origin + unit * start, unit, std::min(rayLen - start, 2.0f))) {
            result.position = exact->position;
            result.normal = exact->normal;
            result.distance = start + exact->distance;
        }
    }
    return result;
}

std::optional<float> PhysicsWorld::TerrainColliderHeight(float x, float z) const {
    if (!m_impl->running || m_impl->terrain.entity == entt::null) return std::nullopt;
    JPH::BodyLockRead lock(m_impl->physicsSystem->GetBodyLockInterface(), m_impl->terrain.body);
    if (!lock.Succeeded()) return std::nullopt;
    const JPH::Shape* shape = lock.GetBody().GetShape();
    const float top = m_impl->terrain.maxHeight + 1.0f, length = top + 1.0f;
    const JPH::RayCast down{ToJolt(glm::vec3(x - m_impl->terrain.position.x, top, z - m_impl->terrain.position.z)) - shape->GetCenterOfMass(), JPH::Vec3(0, -length, 0)};
    JPH::RayCastResult hit;
    if (!shape->CastRay(down, JPH::SubShapeIDCreator(), hit)) return std::nullopt;
    return m_impl->terrain.position.y + top - hit.mFraction * length;
}

std::vector<entt::entity> PhysicsWorld::GetPartBoundsInBox(
    const World& world,
    const glm::mat4& cframe,
    const glm::vec3& size,
    const SpatialFilter* filter
) const {
    std::vector<entt::entity> results;
    if (!m_impl->running || !m_impl->physicsSystem) return results;

    const glm::vec3 halfExtents = glm::max(size * 0.5f, glm::vec3(0.005f));
    const float minExtent = std::min({halfExtents.x, halfExtents.y, halfExtents.z});
    const float convexRadius = std::min(JPH::cDefaultConvexRadius, minExtent * 0.25f);
    JPH::BoxShape boxShape(ToJolt(halfExtents), convexRadius);

    const glm::vec3 pos(cframe[3]);
    const glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(cframe)));
    const JPH::RMat44 transform = JPH::RMat44::sRotationTranslation(ToJolt(rot), ToJoltR(pos));

    JPH::CollideShapeSettings settings;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    SpatialQueryBodyFilter bodyFilter(world, filter, false, true);

    m_impl->physicsSystem->GetNarrowPhaseQuery().CollideShape(
        &boxShape, JPH::Vec3::sReplicate(1.0f), transform, settings, ToJoltR(pos), collector, {}, {}, bodyFilter
    );

    const int maxParts = filter ? filter->maxParts : 0;
    std::unordered_set<entt::entity> seen;
    seen.reserve(collector.mHits.size());
    results.reserve(collector.mHits.size());

    const auto& lockIf = m_impl->physicsSystem->GetBodyLockInterface();
    for (const auto& hit : collector.mHits) {
        JPH::BodyLockRead lock(lockIf, hit.mBodyID2);
        if (!lock.Succeeded()) continue;
        const entt::entity e = UserDataToEntity(lock.GetBody().GetUserData());
        if (!world.IsValid(e) || !seen.insert(e).second) continue;
        results.push_back(e);
        if (maxParts > 0 && static_cast<int>(results.size()) >= maxParts) break;
    }
    return results;
}

std::vector<entt::entity> PhysicsWorld::GetPartBoundsInRadius(
    const World& world,
    const glm::vec3& position,
    float radius,
    const SpatialFilter* filter
) const {
    std::vector<entt::entity> results;
    if (!m_impl->running || !m_impl->physicsSystem) return results;

    JPH::SphereShape sphereShape(std::max(radius, 0.005f));
    const JPH::RMat44 transform = JPH::RMat44::sTranslation(ToJoltR(position));

    JPH::CollideShapeSettings settings;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    SpatialQueryBodyFilter bodyFilter(world, filter, false, true);

    m_impl->physicsSystem->GetNarrowPhaseQuery().CollideShape(
        &sphereShape, JPH::Vec3::sReplicate(1.0f), transform, settings, ToJoltR(position), collector, {}, {}, bodyFilter
    );

    const int maxParts = filter ? filter->maxParts : 0;
    std::unordered_set<entt::entity> seen;
    seen.reserve(collector.mHits.size());
    results.reserve(collector.mHits.size());

    const auto& lockIf = m_impl->physicsSystem->GetBodyLockInterface();
    for (const auto& hit : collector.mHits) {
        JPH::BodyLockRead lock(lockIf, hit.mBodyID2);
        if (!lock.Succeeded()) continue;
        const entt::entity e = UserDataToEntity(lock.GetBody().GetUserData());
        if (!world.IsValid(e) || !seen.insert(e).second) continue;
        results.push_back(e);
        if (maxParts > 0 && static_cast<int>(results.size()) >= maxParts) break;
    }
    return results;
}

void PhysicsWorld::SetGravity(const glm::vec3& gravity) {
    m_impl->gravity = gravity;
    if (m_impl->physicsSystem) {
        m_impl->physicsSystem->SetGravity(ToJolt(gravity));
    }
}

glm::vec3 PhysicsWorld::GetGravity() const {
    return m_impl->gravity;
}

void PhysicsWorld::GatherDebugBoxes(const World& world, std::vector<DebugColliderBox>& outBoxes) const {
    outBoxes.clear();
    const auto& reg = world.Registry();

    if (m_impl->running && m_impl->physicsSystem) {
        const auto& lockIf = m_impl->physicsSystem->GetBodyLockInterface();
        outBoxes.reserve(m_impl->entityToBody.size());
        for (const auto& [ent, bodyId] : m_impl->entityToBody) {
            if (!world.IsValid(ent)) continue;
            const auto* phys = reg.try_get<PhysicsBodyComponent>(ent);
            if (!phys) continue;

            JPH::BodyLockRead lock(lockIf, bodyId);
            if (!lock.Succeeded()) continue;
            const JPH::Body& body = lock.GetBody();
            JPH::AABox localBounds = body.GetShape()->GetLocalBounds();

            DebugColliderBox box;
            glm::vec3 pos = FromJoltR(body.GetPosition());
            glm::quat rot = FromJolt(body.GetRotation());
            box.worldMatrix = glm::translate(glm::mat4(1.0f), pos) * glm::mat4_cast(rot);
            box.localCenter = FromJolt(localBounds.GetCenter());
            box.halfExtents = FromJolt(localBounds.GetExtent());
            box.anchored = phys->anchored;
            box.canCollide = phys->canCollide;
            outBoxes.push_back(box);
        }
        return;
    }

    auto view = reg.view<TransformComponent, PhysicsBodyComponent>();
    outBoxes.reserve(view.size_hint());
    for (entt::entity ent : view) {
        if (!world.IsDescendantOf(ent, world.GetWorkspace())) continue;
        const auto& tr = view.get<TransformComponent>(ent);
        const auto& phys = view.get<PhysicsBodyComponent>(ent);

        DebugColliderBox box;
        box.worldMatrix = tr.worldMatrix;
        box.anchored = phys.anchored;
        box.canCollide = phys.canCollide;

        glm::vec3 safeSize = glm::max(tr.size, glm::vec3(0.05f));
        MeshColliderData meshData;
        if (m_impl->meshProvider && m_impl->meshProvider(world, ent, meshData)) {
            box.localCenter = meshData.localAabbCenter * safeSize;
            box.halfExtents = glm::max(meshData.localAabbHalfExtents * safeSize, glm::vec3(0.025f));
        } else {
            box.localCenter = glm::vec3(0.0f);
            box.halfExtents = safeSize * 0.5f;
        }
        outBoxes.push_back(box);
    }
}

} // namespace velvet