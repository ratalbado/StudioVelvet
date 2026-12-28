#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/ecs/Components.hpp"

namespace velvet {

class World {
public:
    World();

    void ResetEmpty();
    void PopulateDefaultScene();

    entt::registry& Registry() { return m_registry; }
    const entt::registry& Registry() const { return m_registry; }

    entt::entity GetDataModel() const { return m_dataModel; }
    entt::entity GetWorkspace() const { return m_workspace; }
    entt::entity GetLighting() const { return m_lighting; }
    entt::entity GetSoundService() const { return m_soundService; }
    entt::entity GetStarterGui() const { return m_starterGui; }
    entt::entity GetReplicatedStorage() const { return m_replicatedStorage; }
    entt::entity GetServerStorage() const { return m_serverStorage; }

    const LightingComponent& GetLightingSettings() const;
    const SoundServiceComponent& GetSoundServiceSettings() const;

    bool IsValid(entt::entity entity) const {
        return entity != entt::null && m_registry.valid(entity);
    }

    bool IsProtectedService(entt::entity entity) const {
        return entity == m_dataModel         || entity == m_workspace ||
               entity == m_lighting          || entity == m_soundService ||
               entity == m_starterGui        || entity == m_replicatedStorage ||
               entity == m_serverStorage;
    }

    // Permanent Instance ids (see UuidComponent). The services always have the same five.
    uint64_t GetUuid(entt::entity entity) const;
    entt::entity FindByUuid(uint64_t uuid) const;       // entt::null if there is none
    bool SetUuid(entt::entity entity, uint64_t uuid);   // False if another Instance has it

    entt::entity CreateInstance(ClassType type, const std::string& name, entt::entity parent = entt::null);
    entt::entity CreateInstanceByClassName(std::string_view className, entt::entity parent = entt::null);

    void DestroyEntity(entt::entity entity);
    entt::entity CloneEntity(entt::entity source, entt::entity newParent = entt::null);

    bool SetParent(entt::entity child, entt::entity newParent, bool keepWorldTransform = false);
    void MoveBefore(entt::entity child, entt::entity sibling); // Order among the children of their parent. Null = last
    bool IsDescendantOf(entt::entity entity, entt::entity potentialAncestor) const;

    entt::entity FindFirstChild(entt::entity parent, std::string_view name, bool recursive = false) const;
    entt::entity FindFirstChildOfClass(entt::entity parent, std::string_view className) const;
    entt::entity FindFirstChildWhichIsA(entt::entity parent, std::string_view className, bool recursive = false) const;
    std::vector<entt::entity> GetChildren(entt::entity parent) const;
    std::vector<entt::entity> GetDescendants(entt::entity parent) const;
    std::string GetFullName(entt::entity entity) const;

    void MarkTransformDirty(entt::entity entity);
    void UpdateTransforms();

    glm::mat4 GetWorldMatrix(entt::entity entity);
    void SetWorldTransform(entt::entity entity, const glm::vec3& worldPos, const glm::quat& worldRot);

    void CloneTo(World& dst) const;

private:
    void UnlinkFromParent(entt::entity child);
    void AppendChild(entt::entity parent, entt::entity child);
    void DestroyRecursive(entt::entity entity);
    void UpdateSubtreeTransforms(entt::entity entity, const glm::mat4& parentWorld, bool parentDirty);

    void AssignUuid(entt::entity entity, uint64_t uuid);

    entt::registry m_registry;
    std::unordered_map<uint64_t, entt::entity> m_byUuid;
    entt::entity m_dataModel    = entt::null;
    entt::entity m_workspace    = entt::null;
    entt::entity m_lighting     = entt::null;
    entt::entity m_soundService      = entt::null;
    entt::entity m_starterGui        = entt::null;
    entt::entity m_replicatedStorage = entt::null;
    entt::entity m_serverStorage     = entt::null;
};

} // namespace velvet