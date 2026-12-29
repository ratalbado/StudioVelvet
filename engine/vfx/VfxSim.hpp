#pragma once

// The simulation behind VfxManager. No OpenGL in here. All memory is allocated when a layer is
// prepared or changed; stepping never touches the heap.

#include <array>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"
#include "engine/vfx/VfxAdjust.hpp"
#include "engine/vfx/VfxMeshes.hpp"
#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

class AnimationManager;
class PhysicsWorld;

namespace vfx {

struct Rng {
    uint32_t state = 0x12345678u;
    void Seed(uint32_t seed) { state = seed * 2654435761u ^ 0x9E3779B9u; if (!state) state = 1u; }
    uint32_t Next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    float Next01() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }
    float Range(float low, float high) { return low + (high - low) * Next01(); }
    glm::vec3 Range(const glm::vec3& low, const glm::vec3& high) { const float x = Range(low.x, high.x), y = Range(low.y, high.y); return {x, y, Range(low.z, high.z)}; }
};

// The same number for the same particle every time. `salt` separates properties.
inline float ParticleRandom(float seed, int salt) {
    const float x = seed * 91.3458f + static_cast<float>(salt) * 0.61803399f;
    return x - static_cast<float>(static_cast<int>(x));
}

// A VfxValue ready for the inner loops: curves become tables
inline constexpr int kTableSize = 64;
template <class T> struct Table {
    std::array<T, kTableSize + 2> values{};
    T At(float t) const {
        const float x = std::clamp(t, 0.0f, 1.0f) * static_cast<float>(kTableSize);
        const int i = static_cast<int>(x);
        return values[static_cast<size_t>(i)] + (values[static_cast<size_t>(i) + 1] - values[static_cast<size_t>(i)]) * (x - static_cast<float>(i));
    }
};
struct Value {
    VfxValueMode mode = VfxValueMode::Constant;
    float a = 0.0f, b = 0.0f;
    Table<float> table;

    void Compile(const VfxValue& v);
    bool IsConstant() const { return mode == VfxValueMode::Constant; }
    float At(float age01, float seed, int salt) const {
        return mode == VfxValueMode::Curve ? table.At(age01) : mode == VfxValueMode::Random ? a + (b - a) * ParticleRandom(seed, salt) : a;
    }
    float Highest() const;
};

enum Lane { PosX, PosY, PosZ, VelX, VelY, VelZ, RotX, RotY, RotZ, SpinX, SpinY, SpinZ, Age, InvLife, Size, Seed, Stuck, kLaneCount };

// Structure of arrays, densely packed
struct Pool {
    std::unique_ptr<float[]> memory;
    std::array<float*, kLaneCount> lanes{};
    int count = 0, capacity = 0;

    void Resize(int newCapacity); // Keeps the particles that fit
    void Kill(int i) {
        const int last = --count;
        if (i != last) for (float* lane : lanes) lane[i] = lane[last];
    }
    glm::vec3 Position(int i) const { return {lanes[PosX][i], lanes[PosY][i], lanes[PosZ][i]}; }
    glm::vec3 Velocity(int i) const { return {lanes[VelX][i], lanes[VelY][i], lanes[VelZ][i]}; }
};

struct TrailPoint {
    glm::vec3 pos, axis;
    float birth, dist;
    bool start; // Not connected to the point before
};
struct Strand {
    int first = 0, count = 0; // Ring buffer
    TrailPoint head{};        // Where the emitter is now
    bool open = false;        // The head belongs to the trail
};
inline constexpr int kMaxStrands = 16;

struct Layer {
    VfxEmitterConfig source; // As in the component
    VfxEmitterConfig config; // With the size and amount of the whole effect. Everything below was made from this
    bool prepared = false;
    float perOne = 1.0f;     // Times the sub-emitter counts, see MakesOne

    std::array<Value, kVfxPropertyCount> properties;
    Table<float> size, dissolve;
    Table<glm::vec4> color; // Linear light
    struct Force { Value strength; };
    std::vector<Force> forces;    // Like config.forces
    std::vector<int> subTargets;  // Like config.subEmitters, -1 = no such layer
    const VfxMeshData* surface = nullptr;
    int surfaceVersion = 0;
    bool surfaceMissing = false;
    float sizeScale = 1.0f;       // From config.sizeParamName
    float largest = 1.0f;         // Highest factor on the particle size

    Pool pool;
    std::unique_ptr<TrailPoint[]> trail;
    int trailCapacity = 0; // Per strand
    std::array<Strand, kMaxStrands> strands;
    std::vector<int> burstsFired;
    Rng rng; // One per layer, so changing a layer does not change the others

    float spawnRest = 0.0f, moveRest = 0.0f;
    glm::mat4 origin{1.0f}, lastOrigin{1.0f};
    bool hasLastOrigin = false;
    bool active = false; // Spawning right now
    float age = 0.0f;    // Time since startDelay in this loop
    glm::vec3 beamStart{0.0f}, beamEnd{0.0f};
    glm::vec3 low{0.0f}, high{0.0f}; // World bounds, if hasBounds
    bool hasBounds = false;

    const Value& Property(VfxProperty p) const { return properties[static_cast<size_t>(p)]; }
    TrailPoint& Point(int strand, int i) const { return trail[static_cast<size_t>(strand * trailCapacity + (strands[static_cast<size_t>(strand)].first + i) % trailCapacity)]; }
    void Clear();
};

struct System {
    std::vector<std::unique_ptr<Layer>> layers;
    uint32_t seed = 1;
    float time = 0.0f;    // Within one loop
    float elapsed = 0.0f; // Since it was reset, never wraps
    int fixedSteps = 0;   // Steps of kFixedStep since the reset, -1 after any other step
    bool emitting = true;
    bool started = false;
    glm::mat4 matrix{1.0f};
    bool hasMatrix = false;
    glm::vec3 start{0.0f}; // Where it was at first
    float scale = 1.0f, amount = 1.0f; // SizeOf and AmountOf the component
    Tint tint;
    glm::vec3 low{0.0f}, high{0.0f};
    bool hasBounds = false;

    int Particles() const { int n = 0; for (const auto& l : layers) n += l->pool.count; return n; }
    int TrailPoints() const { int n = 0; for (const auto& l : layers) for (const Strand& s : l->strands) n += s.count; return n; }
    void Clear();
};
inline constexpr float kFixedStep = 1.0f / 60.0f;

using GroundProvider = std::function<bool(const World&, float x, float z, float& y, glm::vec3& normal)>;

class Simulator {
public:
    Simulator();

    // Makes the runtime match the component. Cheap when nothing changed.
    void Prepare(System& s, const VfxSystemComponent& c, AnimationManager* anim);
    void Reset(System& s, const VfxSystemComponent& c, uint64_t uuid) const;

    struct Frame {
        World& world;
        const PhysicsWorld* physics = nullptr;
        AnimationManager* anim = nullptr;
        float dt = 0.0f;
        float spawnScale = 1.0f; // Distance LOD
        float share = 1.0f;      // Part of the way to where the system is now, when a step is cut into several
    };
    void Step(System& s, const VfxSystemComponent& c, entt::entity e, const Frame& frame);
    void Burst(System& s, const VfxSystemComponent& c, entt::entity e, const Frame& frame, int count, const std::string& layer);

    void ForgetMesh(const std::string& path); // Empty = all files
    VfxMeshData LoadMesh(const std::string& path, AnimationManager* anim) const;

    int maxParticles = 0, liveParticles = 0;
    GroundProvider ground;
    std::unordered_map<const World*, float> floors; // Flat ground for previews

private:
    struct Event { int layer, count, depth; glm::vec3 pos, normal, velocity; };
    struct Hit { glm::vec3 pos, normal; };

    void Compile(const System& s, Layer& l, const VfxEmitterConfig& c, AnimationManager* anim);
    void Advance(System& s, const VfxSystemComponent& c, entt::entity e, const Frame& frame);
    void Simulate(System& s, Layer& l, const VfxSystemComponent& c, const Frame& f, const glm::mat4& moved);
    void Collide(Layer& l, const VfxForce& force, const Frame& f, bool shifted, float scale);
    void Emit(System& s, Layer& l, const VfxSystemComponent& c, const Frame& f, float from, float to, float late);
    void Trail(System& s, Layer& l, const Frame& f, float from, float to);
    void Spawn(System& s, Layer& l, const Frame& f, const glm::mat4& at, const glm::vec3& emitterVelocity, float age, const Event* from);
    bool OnBone(System& s, Layer& l, const Frame& f, glm::vec3& pos);
    void AddEvents(Layer& l, VfxSubEmitterTrigger trigger, const glm::vec3& pos, const glm::vec3& normal, const glm::vec3& velocity, int depth);
    void RunEvents(System& s, const Frame& f);
    static void Measure(Layer& l);
    bool Cast(const Frame& f, const glm::vec3& from, const glm::vec3& move, Hit& hit) const;
    glm::mat4 SystemMatrix(const VfxSystemComponent& c, entt::entity e, const Frame& f) const;
    glm::mat4 Anchor(const VfxAnchor& a, const VfxSystemComponent& c, const System& s, const Frame& f) const;
    void Evaluate(const Value& v, int salt, const Pool& p, std::vector<float>& lane) const;

    entt::entity m_entity = entt::null;
    std::vector<Event> m_events; // Never grows while stepping
    std::vector<float> m_ages, m_factor, m_strength, m_speed;
    std::array<std::vector<float>, 3> m_shift; // Movement besides the velocity
    std::unordered_map<std::string, std::unique_ptr<VfxMeshData>> m_surfaces;
    int m_surfaceVersion = 0;
};

float FloatParam(const VfxSystemComponent& c, const std::string& name, float fallback);
bool VectorParam(const VfxSystemComponent& c, const std::string& name, glm::vec3& out);
glm::vec3 CurlNoise(const glm::vec3& p); // Swirls without sources or sinks

} // namespace vfx
} // namespace velvet
