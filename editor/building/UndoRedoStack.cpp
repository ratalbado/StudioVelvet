#include "editor/building/UndoRedoStack.hpp"

#include <algorithm>

#include "engine/core/Json.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

template <typename Fn>
void ForSubtree(const World& world, entt::entity e, Fn&& fn) {
    fn(e);
    for (const entt::entity child : world.GetChildren(e)) if (!world.IsProtectedService(child)) ForSubtree(world, child, fn);
}

std::string* Find(InstanceProperties& properties, const std::string& key) {
    for (auto& [name, json] : properties) if (name == key) return &json;
    return nullptr;
}

} // namespace

UndoRedoStack::State UndoRedoStack::Capture(const World& world, uint64_t uuid) {
    State s;
    const entt::entity e = world.FindByUuid(uuid);
    if (e == entt::null) return s;
    const auto& h = world.Registry().get<HierarchyComponent>(e);
    s.exists = true;
    s.parent = world.GetUuid(h.parent);
    s.next = world.GetUuid(h.nextSibling);
    s.className = ClassTypeToString(world.Registry().get<InstanceComponent>(e).classType);
    s.properties = SerializeInstanceProperties(world, e);
    if (const auto* terrain = world.Registry().try_get<TerrainComponent>(e)) s.grid = terrain->grid;
    return s;
}

// -----------------------------------------------------------------------------
// Recording
// -----------------------------------------------------------------------------

void UndoRedoStack::Begin(std::string name, std::vector<uint64_t> selection) {
    if (m_depth++ > 0) return;
    m_open = {};
    m_open.step.name = std::move(name);
    m_open.step.selectedBefore = std::move(selection);
}

void UndoRedoStack::AddTracked(const World& world, uint64_t uuid, bool isNew) {
    if (uuid == 0 || !m_open.index.try_emplace(uuid, m_open.step.changes.size()).second) return;
    State before = isNew ? State{} : Capture(world, uuid);
    // The place among the siblings as it was before this step: not next to something that only came here now
    while (before.next != 0) {
        const auto known = m_open.index.find(before.next);
        const bool isGuest = known != m_open.index.end() && m_open.step.changes[known->second].before.parent != before.parent;
        if (!isGuest && std::find(m_open.created.begin(), m_open.created.end(), before.next) == m_open.created.end()) break;
        before.next = world.GetUuid(world.Registry().get<HierarchyComponent>(world.FindByUuid(before.next)).nextSibling);
    }
    m_open.step.changes.push_back(Change{uuid, std::move(before), {}});
}

void UndoRedoStack::Track(const World& world, uint64_t uuid, bool subtree) {
    const entt::entity e = world.FindByUuid(uuid);
    if (m_depth == 0 || e == entt::null) return;
    // Created in this very step? Then there is no "before".
    for (entt::entity p = e; p != entt::null; p = world.Registry().get<HierarchyComponent>(p).parent) {
        const uint64_t id = world.GetUuid(p);
        if (m_open.index.contains(id)) break; // Was here already, and maybe moved into something new
        if (std::find(m_open.created.begin(), m_open.created.end(), id) != m_open.created.end()) return;
    }
    if (!subtree || world.IsProtectedService(e)) AddTracked(world, uuid, false);
    else ForSubtree(world, e, [&](entt::entity x) { AddTracked(world, world.GetUuid(x), false); });
}

void UndoRedoStack::TrackCreated(uint64_t uuid) { if (m_depth > 0) m_open.created.push_back(uuid); }

// Everything new. Older Instances that were moved into something new are not, nor is what they contain.
std::vector<uint64_t> UndoRedoStack::FindCreated(const World& world) const {
    std::vector<uint64_t> found;
    std::unordered_set<uint64_t> seen;
    std::function<void(entt::entity)> visit = [&](entt::entity e) {
        const uint64_t uuid = world.GetUuid(e);
        if (uuid == 0 || m_open.index.contains(uuid) || !seen.insert(uuid).second) return;
        found.push_back(uuid);
        for (const entt::entity child : world.GetChildren(e)) visit(child);
    };
    for (const uint64_t root : m_open.created) visit(world.FindByUuid(root));
    return found;
}

bool UndoRedoStack::Commit(const World& world, std::vector<uint64_t> selection) {
    if (m_depth == 0 || --m_depth > 0) return false;
    for (const uint64_t uuid : FindCreated(world)) AddTracked(world, uuid, true);
    Step step = std::move(m_open.step);
    m_open = {};
    step.selectedAfter = std::move(selection);

    for (Change& c : step.changes) {
        c.after = Capture(world, c.uuid);
        const TerrainGridPtr gridBefore = std::move(c.before.grid), gridAfter = std::move(c.after.grid);
        if (!c.before.exists || !c.after.exists) {
            if (gridBefore) c.before.properties.emplace_back("terrainGrid", JsonEscape(EncodeTerrainText(*gridBefore)));
            if (gridAfter) c.after.properties.emplace_back("terrainGrid", JsonEscape(EncodeTerrainText(*gridAfter)));
            continue;
        }
        // Keep only what differs: smaller, and other edits to the same Instance stay
        InstanceProperties before, after;
        for (auto& [key, json] : c.after.properties) {
            std::string* old = Find(c.before.properties, key);
            if (old && *old == json) continue;
            if (old && key == "lighting") KeepLightingChanges(*old, json); // 200 settings in one property
            if (old) before.emplace_back(key, *old);
            after.emplace_back(key, std::move(json));
        }
        if (gridBefore && gridAfter) {
            if (const TerrainChange change = DiffTerrain(*gridBefore, *gridAfter); !change.rect.Empty()) {
                const bool sameSize = gridBefore->Resolution() == gridAfter->Resolution();
                before.emplace_back("terrainGrid", JsonEscape(sameSize ? EncodeTerrainText(*gridBefore, change) : EncodeTerrainText(*gridBefore)));
                after.emplace_back("terrainGrid", JsonEscape(EncodeTerrainText(*gridAfter, change)));
            }
        }
        c.before.properties = std::move(before);
        c.after.properties = std::move(after);
    }
    std::erase_if(step.changes, [](const Change& c) {
        if (!c.before.exists && !c.after.exists) return true;
        return c.before.exists && c.after.exists && c.before.parent == c.after.parent && c.after.properties.empty();
    });
    if (step.changes.empty()) return false;
    Push(std::move(step));
    return true;
}

void UndoRedoStack::Push(Step step) {
    step.bytes = sizeof(Step);
    for (const Change& c : step.changes) {
        step.bytes += sizeof(Change);
        for (const State* s : {&c.before, &c.after}) for (const auto& [key, json] : s->properties) step.bytes += 2 * sizeof(std::string) + key.capacity() + json.capacity();
    }
    for (const Step& s : m_redo) m_bytes -= s.bytes;
    m_redo.clear();
    m_bytes += step.bytes;
    m_undo.push_back(std::move(step));
    while (m_undo.size() > 1 && (m_undo.size() > kMaxSteps || m_bytes > kMaxBytes)) {
        m_bytes -= m_undo.front().bytes;
        m_undo.pop_front();
    }
}

void UndoRedoStack::Cancel(World& world) {
    if (m_depth == 0) return;
    m_depth = 0;
    Step step = std::move(m_open.step);
    for (const uint64_t uuid : FindCreated(world)) step.changes.push_back(Change{uuid, {}, Capture(world, uuid)});
    m_open = {};
    ApplyStep(world, step, false, {});
    for (const Change& c : step.changes) {
        auto* terrain = c.before.grid ? world.Registry().try_get<TerrainComponent>(world.FindByUuid(c.uuid)) : nullptr;
        if (terrain) terrain->grid = c.before.grid;
    }
}

void UndoRedoStack::Clear() {
    m_undo.clear();
    m_redo.clear();
    m_bytes = 0;
    Forget();
}

// -----------------------------------------------------------------------------
// Undo and redo
// -----------------------------------------------------------------------------

bool UndoRedoStack::IsLocked(const World& world, const Step& step, const Hooks& hooks, std::string& by) {
    if (!hooks.lockedBy) return false;
    for (const Change& c : step.changes) {
        if (world.FindByUuid(c.uuid) == entt::null) continue;
        by = hooks.lockedBy(c.uuid);
        if (!by.empty()) return true;
    }
    return false;
}

bool UndoRedoStack::ApplyStep(World& world, const Step& step, bool forward, const Hooks& hooks) {
    auto from = [&](const Change& c) -> const State& { return forward ? c.before : c.after; };
    auto to = [&](const Change& c) -> const State& { return forward ? c.after : c.before; };
    auto resolveParent = [&](uint64_t uuid) { return world.FindByUuid(uuid); };
    bool any = false;

    // 1. Bring back Instances and move them to their parent. A parent can be later in the list, so
    //    this repeats while it helps. What a teammate deleted meanwhile stays deleted.
    std::unordered_map<uint64_t, const State*> placed; // New here, or under another parent
    std::vector<const Change*> waiting;
    for (const Change& c : step.changes) if (to(c).exists) waiting.push_back(&c);
    for (bool progress = true; progress && !waiting.empty();) {
        progress = false;
        std::erase_if(waiting, [&](const Change* c) {
            const State& target = to(*c);
            entt::entity e = world.FindByUuid(c->uuid);
            const entt::entity parent = resolveParent(target.parent);
            if (e == entt::null) {
                if (from(*c).exists) return true; // Deleted by someone else
                const auto type = InstanceClassFromString(target.className);
                if (!type) return true;
                if (parent == entt::null) return false;
                e = world.CreateInstance(*type, target.className, parent);
                world.SetUuid(e, c->uuid);
                placed[c->uuid] = &target;
            } else if (target.parent != from(*c).parent && !world.IsProtectedService(e) && world.Registry().get<HierarchyComponent>(e).parent != parent) {
                if (parent == entt::null || !world.SetParent(e, parent, false)) return false;
                placed[c->uuid] = &target;
            }
            progress = any = true;
            return true;
        });
    }

    // 2. Values
    for (const Change& c : step.changes) {
        const entt::entity e = to(c).exists ? world.FindByUuid(c.uuid) : entt::null;
        if (e == entt::null) continue;
        for (const auto& [key, json] : to(c).properties) {
            JsonValue value;
            if (JsonParser(json).Parse(value)) ApplyInstanceProperty(world, e, key, value);
        }
        world.MarkTransformDirty(e);
        any = true;
    }

    // 3. The old order among siblings. The one that comes after goes first. Backwards, because each
    //    was looked at after the ones before it in the list had moved already.
    std::vector<uint64_t> chain;
    for (auto change = step.changes.rbegin(); change != step.changes.rend(); ++change) {
        if (!placed.contains(change->uuid)) continue;
        chain.assign(1, change->uuid);
        for (auto next = placed.find(placed.at(chain.back())->next); next != placed.end() && std::find(chain.begin(), chain.end(), next->first) == chain.end() && chain.size() <= placed.size(); next = placed.find(placed.at(chain.back())->next)) {
            chain.push_back(next->first);
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const State* target = placed.at(*it);
            const entt::entity next = world.FindByUuid(target->next);
            if (target->next == 0 || next != entt::null) world.MoveBefore(world.FindByUuid(*it), next); // Else a teammate deleted it
            placed.erase(*it);
        }
    }

    // 4. Last, so that Instances could move out first
    for (const Change& c : step.changes) {
        const entt::entity e = to(c).exists || !from(c).exists ? entt::null : world.FindByUuid(c.uuid);
        if (e == entt::null || world.IsProtectedService(e)) continue;
        if (!forward) { // Undoing "Group" must not delete what a teammate put into the group since
            for (const entt::entity child : world.GetChildren(e)) {
                const uint64_t id = world.GetUuid(child);
                if (std::none_of(step.changes.begin(), step.changes.end(), [&](const Change& o) { return o.uuid == id; })) world.SetParent(child, world.Registry().get<HierarchyComponent>(e).parent, true);
            }
        }
        if (hooks.beforeDestroy) ForSubtree(world, e, hooks.beforeDestroy);
        world.DestroyEntity(e);
        any = true;
    }
    return any;
}

UndoRedoStack::Result UndoRedoStack::Undo(World& world, const Hooks& hooks, std::vector<uint64_t>& selection, std::string& name) {
    if (m_undo.empty() || m_depth > 0) return Result::Nothing;
    if (IsLocked(world, m_undo.back(), hooks, name)) return Result::Locked;
    Step step = std::move(m_undo.back());
    m_undo.pop_back();
    name = step.name;
    const bool done = ApplyStep(world, step, false, hooks);
    selection = step.selectedBefore;
    m_redo.push_back(std::move(step));
    return done ? Result::Done : Result::Gone;
}

UndoRedoStack::Result UndoRedoStack::Redo(World& world, const Hooks& hooks, std::vector<uint64_t>& selection, std::string& name) {
    if (m_redo.empty() || m_depth > 0) return Result::Nothing;
    if (IsLocked(world, m_redo.back(), hooks, name)) return Result::Locked;
    Step step = std::move(m_redo.back());
    m_redo.pop_back();
    name = step.name;
    const bool done = ApplyStep(world, step, true, hooks);
    selection = step.selectedAfter;
    m_undo.push_back(std::move(step));
    return done ? Result::Done : Result::Gone;
}

} // namespace velvet
