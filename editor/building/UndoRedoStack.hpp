#pragma once

// Undo and redo for the edit world. A step holds what each touched Instance was before and after,
// found by UUID. So it still works after the Instance was deleted and brought back, and never puts
// back anything else, e.g. what teammates changed meanwhile. Team Create notices the restored
// values like any other edit and sends them.

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "engine/ecs/World.hpp"
#include "engine/scene/SceneSerializer.hpp"

namespace velvet {

class UndoRedoStack {
public:
    static constexpr size_t kMaxSteps = 100;
    static constexpr size_t kMaxBytes = 128u * 1024u * 1024u; // Older steps are dropped above this

    struct Hooks {
        std::function<std::string(uint64_t uuid)> lockedBy;  // Name of the teammate editing it (or something in it)
        std::function<void(entt::entity)> beforeDestroy;     // For every Instance that goes away
    };
    enum class Result { Nothing, Done, Locked, Gone };

    // Recording: Begin, Track what will change, change it, Commit. A Begin inside another one
    // joins it, so "insert" and "rename" can become one step.
    void Begin(std::string name, std::vector<uint64_t> selection);
    void Track(const World& world, uint64_t uuid, bool subtree = false);
    void TrackCreated(uint64_t uuid); // A new Instance, with everything in it by the time of Commit
    bool Commit(const World& world, std::vector<uint64_t> selection); // False if nothing changed
    void Cancel(World& world);        // Puts everything back, e.g. Escape during a drag
    void Forget() { m_open = {}; m_depth = 0; }
    void Rename(std::string name) { if (m_depth == 1) m_open.step.name = std::move(name); }
    bool IsRecording() const { return m_depth > 0; }

    // On success, `selection` is what was selected at that point and `name` the step.
    Result Undo(World& world, const Hooks& hooks, std::vector<uint64_t>& selection, std::string& name);
    Result Redo(World& world, const Hooks& hooks, std::vector<uint64_t>& selection, std::string& name);

    bool CanUndo() const { return !m_undo.empty(); }
    bool CanRedo() const { return !m_redo.empty(); }
    std::string UndoName() const { return m_undo.empty() ? "" : m_undo.back().name; }
    std::string RedoName() const { return m_redo.empty() ? "" : m_redo.back().name; }
    size_t UndoCount() const { return m_undo.size(); }
    size_t RedoCount() const { return m_redo.size(); }
    size_t Bytes() const { return m_bytes; }
    void Clear(); // Another scene was opened

private:
    struct State {
        bool exists = false;
        uint64_t parent = 0, next = 0; // `next`: the sibling after it
        std::string className;
        InstanceProperties properties;
        std::shared_ptr<const TerrainGrid> grid; // Only while recording. Commit stores the changed rectangle instead
    };
    struct Change { uint64_t uuid = 0; State before, after; };
    struct Step {
        std::string name;
        std::vector<Change> changes; // Parents before children
        std::vector<uint64_t> selectedBefore, selectedAfter;
        size_t bytes = 0;
    };
    struct Recording {
        Step step;
        std::unordered_map<uint64_t, size_t> index;
        std::vector<uint64_t> created;
    };

    static State Capture(const World& world, uint64_t uuid);
    static bool ApplyStep(World& world, const Step& step, bool forward, const Hooks& hooks);
    static bool IsLocked(const World& world, const Step& step, const Hooks& hooks, std::string& by);
    void AddTracked(const World& world, uint64_t uuid, bool isNew);
    std::vector<uint64_t> FindCreated(const World& world) const;
    void Push(Step step);

    std::deque<Step> m_undo, m_redo;
    Recording m_open;
    int m_depth = 0;
    size_t m_bytes = 0;
};

} // namespace velvet
