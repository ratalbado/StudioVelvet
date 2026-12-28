#pragma once

// The selected Instances, in the order they were picked. Kept as UUIDs, so the selection survives
// Play/Stop, undo and edits by teammates.

#include <algorithm>
#include <unordered_set>
#include <vector>

#include "engine/ecs/World.hpp"

namespace velvet {

class Selection {
public:
    const std::vector<uint64_t>& Uuids() const { return m_order; }
    bool Contains(uint64_t uuid) const { return m_set.contains(uuid); }
    bool IsEmpty() const { return m_order.empty(); }
    size_t Count() const { return m_order.size(); }
    size_t Version() const { return m_version; } // Changes with every change

    void Clear() { if (!m_order.empty()) { m_order.clear(); m_set.clear(); ++m_version; } }
    void Set(uint64_t uuid) { Set(std::vector<uint64_t>{uuid}); }
    void Set(const std::vector<uint64_t>& uuids) {
        std::vector<uint64_t> order;
        std::unordered_set<uint64_t> set;
        for (const uint64_t uuid : uuids) if (uuid != 0 && set.insert(uuid).second) order.push_back(uuid);
        if (order == m_order) return;
        m_order = std::move(order);
        m_set = std::move(set);
        ++m_version;
    }
    void Add(uint64_t uuid) { // Also makes it the primary one
        if (uuid == 0 || (!m_order.empty() && m_order.back() == uuid)) return;
        if (!m_set.insert(uuid).second) std::erase(m_order, uuid);
        m_order.push_back(uuid);
        ++m_version;
    }
    void Remove(uint64_t uuid) { if (m_set.erase(uuid)) { std::erase(m_order, uuid); ++m_version; } }
    void Toggle(uint64_t uuid) { if (Contains(uuid)) Remove(uuid); else Add(uuid); }

    // The one picked last. Properties shows its values.
    entt::entity Primary(const World& world) const {
        for (auto it = m_order.rbegin(); it != m_order.rend(); ++it) {
            if (const entt::entity e = world.FindByUuid(*it); e != entt::null) return e;
        }
        return entt::null;
    }

    std::vector<entt::entity> Entities(const World& world) const {
        std::vector<entt::entity> result;
        result.reserve(m_order.size());
        for (const uint64_t uuid : m_order) if (const entt::entity e = world.FindByUuid(uuid); e != entt::null) result.push_back(e);
        return result;
    }

    // What move, delete, group etc. act on: no services, and nothing inside something else that is selected
    std::vector<entt::entity> Roots(const World& world) const {
        std::vector<entt::entity> result;
        for (const entt::entity e : Entities(world)) {
            if (world.IsProtectedService(e)) continue;
            bool inside = false;
            for (entt::entity p = world.Registry().get<HierarchyComponent>(e).parent; p != entt::null && !inside; p = world.Registry().get<HierarchyComponent>(p).parent) {
                inside = !world.IsProtectedService(p) && Contains(world.GetUuid(p));
            }
            if (!inside) result.push_back(e);
        }
        return result;
    }

    void DropMissing(const World& world) { // After deletes by teammates or scripts
        if (std::all_of(m_order.begin(), m_order.end(), [&](uint64_t uuid) { return world.FindByUuid(uuid) != entt::null; })) return;
        std::vector<uint64_t> left;
        for (const uint64_t uuid : m_order) if (world.FindByUuid(uuid) != entt::null) left.push_back(uuid);
        Set(left);
    }

private:
    std::vector<uint64_t> m_order;
    std::unordered_set<uint64_t> m_set;
    size_t m_version = 0;
};

} // namespace velvet
