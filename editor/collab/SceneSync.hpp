#pragma once

// Finds what changed in a World since the last sync, as small operations that name Instances by
// UUID, and applies such operations from teammates.

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "editor/collab/ByteStream.hpp"
#include "engine/ecs/World.hpp"
#include "engine/scene/SceneSerializer.hpp"

namespace velvet {

struct SceneOp {
    enum class Type : uint8_t { Create, Delete, Reparent, SetProperties };
    Type type = Type::SetProperties;
    uint64_t uuid = 0;
    uint64_t parent = 0;           // Create, Reparent
    std::string className;         // Create
    InstanceProperties properties; // Create, SetProperties
};
using SceneOps = std::vector<SceneOp>;

void WriteSceneOps(ByteWriter& out, const SceneOps& ops);
bool ReadSceneOps(ByteReader& in, SceneOps& ops);

struct TransformValue {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 size{1.0f};
    bool operator==(const TransformValue&) const = default;
};

// Remembers every Instance as it was when last sent or received.
class SceneSync {
public:
    using DestroyHook = std::function<void(entt::entity)>;

    void Reset(const World& world); // Everything in `world` counts as synced

    // Local changes since the last call. They count as synced from then on.
    SceneOps TakeStructureChanges(const World& world); // Created, deleted and moved Instances
    // `dragging`: leaves out the transform, and sends terrain strokes only as often as the network can take
    SceneOps TakePropertyChanges(const World& world, uint64_t uuid, bool dragging = false);
    SceneOps TakeNextPropertyChanges(const World& world, size_t count); // A few Instances per call, in turns

    // Applies a teammate's operation. False (and no change) if it does not fit the scene any more.
    bool Apply(World& world, const SceneOp& op, const DestroyHook& beforeDestroy);
    bool ApplyTransform(World& world, uint64_t uuid, const TransformValue& transform);

    static SceneOps DescribeSubtree(const World& world, uint64_t uuid); // As Create operations, parents first
    // Clears full paths: only files of the shared project may be loaded because of a teammate
    static void DropOutsidePaths(World& world, entt::entity entity);
    static uint64_t ParentUuid(const World& world, entt::entity entity);

private:
    struct Node {
        uint64_t parent = 0;
        std::map<std::string, std::string> properties; // As JSON text
        std::shared_ptr<const TerrainGrid> grid;       // Changes go out as the rectangle that differs
    };
    void Remember(const World& world, entt::entity entity);

    std::unordered_map<uint64_t, Node> m_nodes;
    std::vector<uint64_t> m_turn; // Instances still to check in this round
    std::chrono::steady_clock::time_point m_nextTerrain{};
};

} // namespace velvet
