#include "editor/collab/SceneSync.hpp"

#include <algorithm>
#include <unordered_set>

#include "engine/core/Json.hpp"
#include "engine/core/Uuid.hpp"
#include "engine/project/Project.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

constexpr size_t kMaxText = 16u * 1024u * 1024u; // One property, e.g. a long script
constexpr double kTerrainBytesPerSecond = 256.0 * 1024.0; // While a brush is moving

std::shared_ptr<const TerrainGrid> GridOf(const World& world, entt::entity e) {
    const auto* terrain = world.Registry().try_get<TerrainComponent>(e);
    return terrain ? terrain->grid : nullptr;
}

bool IsTransformKey(const std::string& key) { return key == "position" || key == "rotation" || key == "size"; }

// Every Instance below the services, parents before children
template <typename Fn>
void ForEachInstance(const World& world, entt::entity parent, Fn&& fn) {
    for (entt::entity child : world.GetChildren(parent)) {
        if (!world.IsProtectedService(child)) fn(child);
        ForEachInstance(world, child, fn);
    }
}

SceneOp DescribeInstance(const World& world, entt::entity e) {
    SceneOp op;
    op.type = SceneOp::Type::Create;
    op.uuid = world.GetUuid(e);
    op.parent = SceneSync::ParentUuid(world, e);
    op.className = ClassTypeToString(world.Registry().get<InstanceComponent>(e).classType);
    op.properties = SerializeInstanceProperties(world, e);
    if (const auto grid = GridOf(world, e)) op.properties.emplace_back("terrainGrid", JsonEscape(EncodeTerrainText(*grid)));
    return op;
}

} // namespace

void WriteSceneOps(ByteWriter& out, const SceneOps& ops) {
    out.Number(static_cast<uint32_t>(ops.size()));
    for (const SceneOp& op : ops) {
        out.Number(op.type).Number(op.uuid).Number(op.parent).Text(op.className);
        out.Number(static_cast<uint32_t>(op.properties.size()));
        for (const auto& [key, json] : op.properties) out.Text(key).Text(json);
    }
}

bool ReadSceneOps(ByteReader& in, SceneOps& ops) {
    const auto count = in.Number<uint32_t>();
    for (uint32_t i = 0; i < count && in.Ok(); ++i) {
        SceneOp op;
        const auto type = in.Number<uint8_t>();
        if (type > static_cast<uint8_t>(SceneOp::Type::SetProperties)) return false;
        op.type = static_cast<SceneOp::Type>(type);
        op.uuid = in.Number<uint64_t>();
        op.parent = in.Number<uint64_t>();
        op.className = in.Text(64);
        const auto properties = in.Number<uint32_t>();
        for (uint32_t p = 0; p < properties && in.Ok(); ++p) {
            std::string key = in.Text(64);
            std::string json = in.Text(kMaxText);
            op.properties.emplace_back(std::move(key), std::move(json));
        }
        ops.push_back(std::move(op));
    }
    return in.Ok();
}

uint64_t SceneSync::ParentUuid(const World& world, entt::entity entity) {
    return world.GetUuid(world.Registry().get<HierarchyComponent>(entity).parent);
}

void SceneSync::Remember(const World& world, entt::entity entity) {
    Node node;
    node.parent = ParentUuid(world, entity);
    for (auto& [key, json] : SerializeInstanceProperties(world, entity)) node.properties[key] = std::move(json);
    node.grid = GridOf(world, entity);
    m_nodes[world.GetUuid(entity)] = std::move(node);
}

void SceneSync::Reset(const World& world) {
    m_nodes.clear();
    m_turn.clear();
    ForEachInstance(world, world.GetDataModel(), [&](entt::entity e) { Remember(world, e); });
    Remember(world, world.GetLighting());
    Remember(world, world.GetSoundService());
}

SceneOps SceneSync::TakeStructureChanges(const World& world) {
    SceneOps ops;
    std::unordered_set<uint64_t> seen;
    ForEachInstance(world, world.GetDataModel(), [&](entt::entity e) {
        const uint64_t uuid = world.GetUuid(e);
        seen.insert(uuid);
        const auto it = m_nodes.find(uuid);
        if (it == m_nodes.end()) {
            ops.push_back(DescribeInstance(world, e));
            Remember(world, e);
        } else if (const uint64_t parent = ParentUuid(world, e); parent != it->second.parent) {
            it->second.parent = parent;
            SceneOp op;
            op.type = SceneOp::Type::Reparent;
            op.uuid = uuid;
            op.parent = parent;
            ops.push_back(std::move(op));
            // Studio keeps the position in the world when it moves something, which changes the local one
            for (SceneOp& change : TakePropertyChanges(world, uuid)) ops.push_back(std::move(change));
        }
    });

    std::vector<uint64_t> gone;
    for (const auto& [uuid, node] : m_nodes) if (uuid >= kFirstRandomUuid && !seen.contains(uuid)) gone.push_back(uuid);
    const std::unordered_set<uint64_t> goneSet(gone.begin(), gone.end());
    for (const uint64_t uuid : gone) {
        if (goneSet.contains(m_nodes[uuid].parent)) continue; // Goes with its parent
        SceneOp op;
        op.type = SceneOp::Type::Delete;
        op.uuid = uuid;
        ops.push_back(std::move(op));
    }
    for (const uint64_t uuid : gone) m_nodes.erase(uuid);
    return ops;
}

SceneOps SceneSync::TakePropertyChanges(const World& world, uint64_t uuid, bool dragging) {
    const entt::entity e = world.FindByUuid(uuid);
    const auto it = m_nodes.find(uuid);
    if (e == entt::null || it == m_nodes.end()) return {};
    SceneOp op;
    op.uuid = uuid;
    for (auto& [key, json] : SerializeInstanceProperties(world, e)) {
        if (dragging && IsTransformKey(key)) continue;
        std::string& known = it->second.properties[key];
        if (known == json) continue;
        known = json;
        op.properties.emplace_back(key, std::move(json));
    }
    const auto now = std::chrono::steady_clock::now();
    if (auto grid = GridOf(world, e); grid && it->second.grid && grid->Version() != it->second.grid->Version() && (!dragging || now >= m_nextTerrain)) {
        if (const TerrainChange change = DiffTerrain(*it->second.grid, *grid); !change.rect.Empty()) {
            std::string text = EncodeTerrainText(*grid, change);
            m_nextTerrain = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(static_cast<double>(text.size()) / kTerrainBytesPerSecond));
            op.properties.emplace_back("terrainGrid", JsonEscape(text));
        }
        it->second.grid = std::move(grid);
    }
    if (op.properties.empty()) return {};
    return {std::move(op)};
}

SceneOps SceneSync::TakeNextPropertyChanges(const World& world, size_t count) {
    if (m_turn.empty()) for (const auto& [uuid, node] : m_nodes) m_turn.push_back(uuid);
    SceneOps ops;
    for (; count > 0 && !m_turn.empty(); --count) {
        const uint64_t uuid = m_turn.back();
        m_turn.pop_back();
        for (SceneOp& op : TakePropertyChanges(world, uuid)) ops.push_back(std::move(op));
    }
    return ops;
}

bool SceneSync::Apply(World& world, const SceneOp& op, const DestroyHook& beforeDestroy) {
    entt::entity e = world.FindByUuid(op.uuid);
    auto parentOf = [&]() -> entt::entity {
        const entt::entity parent = world.FindByUuid(op.parent);
        return parent == world.GetDataModel() ? entt::null : parent;
    };

    switch (op.type) {
        case SceneOp::Type::Create: {
            const entt::entity parent = parentOf();
            const auto type = InstanceClassFromString(op.className);
            if (parent == entt::null || !type || op.uuid < kFirstRandomUuid) return false;
            if (e == entt::null) {
                e = world.CreateInstance(*type, op.className, parent);
                world.SetUuid(e, op.uuid);
            } else if (world.Registry().get<InstanceComponent>(e).classType != *type || !world.SetParent(e, parent)) {
                return false;
            }
            break;
        }
        case SceneOp::Type::Delete: {
            if (e == entt::null || world.IsProtectedService(e)) return false;
            std::vector<entt::entity> all{e};
            ForEachInstance(world, e, [&](entt::entity child) { all.push_back(child); });
            for (const entt::entity x : all) {
                m_nodes.erase(world.GetUuid(x));
                if (beforeDestroy) beforeDestroy(x);
            }
            world.DestroyEntity(e);
            return true;
        }
        case SceneOp::Type::Reparent: {
            const entt::entity parent = parentOf();
            if (e == entt::null || parent == entt::null || !world.SetParent(e, parent)) return false;
            break;
        }
        case SceneOp::Type::SetProperties:
            if (e == entt::null) return false;
            break;
    }

    for (const auto& [key, json] : op.properties) {
        JsonValue value;
        if (IsInstanceProperty(key) && JsonParser(json).Parse(value)) ApplyInstanceProperty(world, e, key, value);
    }
    DropOutsidePaths(world, e);
    Remember(world, e);
    return true;
}

void SceneSync::DropOutsidePaths(World& world, entt::entity entity) {
    ForEachAssetPath(world, entity, [](std::string& path, AssetKind) {
        if (path.starts_with('/') || path.starts_with('\\') || path.find(':') != std::string::npos || path.find("..") != std::string::npos) path.clear();
    });
}

bool SceneSync::ApplyTransform(World& world, uint64_t uuid, const TransformValue& transform) {
    const entt::entity e = world.FindByUuid(uuid);
    auto* c = e != entt::null && !world.IsProtectedService(e) ? world.Registry().try_get<TransformComponent>(e) : nullptr;
    if (!c) return false;
    c->position = transform.position;
    c->rotation = transform.rotation;
    c->size = transform.size;
    world.MarkTransformDirty(e);
    Remember(world, e);
    return true;
}

SceneOps SceneSync::DescribeSubtree(const World& world, uint64_t uuid) {
    SceneOps ops;
    const entt::entity e = world.FindByUuid(uuid);
    if (e == entt::null || world.IsProtectedService(e)) return ops;
    ops.push_back(DescribeInstance(world, e));
    ForEachInstance(world, e, [&](entt::entity child) { ops.push_back(DescribeInstance(world, child)); });
    return ops;
}

} // namespace velvet
