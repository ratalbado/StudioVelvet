// StudioApp: everything that changes the scene as one undo step, and the keyboard shortcuts for it.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

const char* Plural(size_t count) { return count == 1 ? "" : "s"; }

} // namespace

// -----------------------------------------------------------------------------
// Undo and redo
// -----------------------------------------------------------------------------

void StudioApp::RecordEdit(const char* name, const std::function<void()>& change) {
    if (m_isPlaying) { change(); return; } // Stop puts everything back anyway
    EndPropertyEdit();
    m_undo.Begin(name, m_selection.Uuids());
    change();
    m_undo.Commit(m_editWorld, m_selection.Uuids());
}

// Called on a click or key press, before any field sees it. That way it also covers fields that
// change right away, and never includes what teammates did earlier.
void StudioApp::BeginPropertyEdit() {
    if (m_isPlaying || m_editingProperties || m_undo.IsRecording()) return;
    m_editingProperties = true;
    m_editName.clear();
    m_undo.Begin("Edit", m_selection.Uuids());
    for (const entt::entity e : m_selection.Entities(m_editWorld)) if (!LockedByTeammate(e)) m_undo.Track(m_editWorld, m_editWorld.GetUuid(e));
    if (m_editWorld.IsValid(m_activeScript) && !LockedByTeammate(m_activeScript)) m_undo.Track(m_editWorld, m_editWorld.GetUuid(m_activeScript));
    if (const entt::entity lighting = m_editWorld.GetLighting(); m_showLighting && !LockedByTeammate(lighting)) m_undo.Track(m_editWorld, m_editWorld.GetUuid(lighting));
}

void StudioApp::EndPropertyEdit() {
    if (!m_editingProperties) return;
    m_editingProperties = false;
    if (!m_editName.empty()) m_undo.Rename(m_editName);
    m_undo.Commit(m_editWorld, m_selection.Uuids());
}

void StudioApp::ClearUndo() {
    m_undo.Clear();
    m_editingProperties = m_draggingWater = false;
    m_drag = {};
    m_stroke.End();
}

void StudioApp::UndoRedo(bool undo) {
    if (m_isPlaying) return;
    EndPropertyEdit();
    UndoRedoStack::Hooks hooks;
    hooks.lockedBy = [this](uint64_t uuid) {
        const CollabUser* user = m_collab.IsLive() ? m_collab.SubtreeLockedByOther(uuid) : nullptr;
        return user ? user->name : std::string();
    };
    hooks.beforeDestroy = [this](entt::entity e) { m_audio.Stop(m_editWorld, e); };

    std::vector<uint64_t> selection;
    std::string name;
    const char* verb = undo ? "Undo" : "Redo";
    switch (undo ? m_undo.Undo(m_editWorld, hooks, selection, name) : m_undo.Redo(m_editWorld, hooks, selection, name)) {
        case UndoRedoStack::Result::Nothing: ShowPill(undo ? "Nothing to undo" : "Nothing to redo"); break;
        case UndoRedoStack::Result::Locked:  ShowPill(name + " is editing that"); break;
        case UndoRedoStack::Result::Gone:    ShowPill(std::string(verb) + ": " + name + " (deleted by a teammate)"); break;
        case UndoRedoStack::Result::Done:
            m_selection.Set(selection);
            m_selection.DropMissing(m_editWorld);
            ShowPill(std::string(verb) + ": " + name);
            break;
    }
}

// -----------------------------------------------------------------------------
// Shortcuts
// -----------------------------------------------------------------------------

bool StudioApp::CanRun(Action action) const {
    const bool any = !m_selection.IsEmpty();
    switch (action) {
        case Action::Undo:            return !m_isPlaying && m_undo.CanUndo();
        case Action::Redo:            return !m_isPlaying && m_undo.CanRedo();
        case Action::Cut: case Action::Copy: case Action::Duplicate: case Action::Delete:
        case Action::Group: case Action::Ungroup: case Action::Rename: case Action::FocusSelection:
        case Action::RotateSelection: case Action::TiltSelection: return any;
        case Action::Paste:           return !m_clipboard.empty();
        case Action::PasteInto:       return !m_clipboard.empty() && any;
        case Action::Stop:            return m_isPlaying;
        case Action::Save:            return !m_isPlaying;
        case Action::SaveAs:          return !m_isPlaying && !IsGuest();
        default:                      return true;
    }
}

void StudioApp::RunAction(Action action) {
    if (!CanRun(action)) {
        if (action == Action::Undo || action == Action::Redo) UndoRedo(action == Action::Undo); // Says so
        return;
    }
    switch (action) {
        case Action::ToolSelect:       m_tool = Tool::Select; SetTerrainTool(TerrainTool::None); break;
        case Action::ToolMove:         m_tool = Tool::Move; SetTerrainTool(TerrainTool::None); break;
        case Action::ToolScale:        m_tool = Tool::Scale; SetTerrainTool(TerrainTool::None); break;
        case Action::ToolRotate:       m_tool = Tool::Rotate; SetTerrainTool(TerrainTool::None); break;
        case Action::BrushSmaller:     if (IsBrushing()) ResizeBrush(1.0f / 1.15f); break;
        case Action::BrushLarger:      if (IsBrushing()) ResizeBrush(1.15f); break;
        case Action::ToggleSpace:      m_localSpace = !m_localSpace; m_settingsChanged = true; ShowPill(m_localSpace ? "Local axes" : "World axes"); break;
        case Action::ToggleCollisions: m_collisions = !m_collisions; m_settingsChanged = true; ShowPill(m_collisions ? "Collisions on" : "Collisions off"); break;
        case Action::RotateSelection:  TurnSelected({0.0f, 1.0f, 0.0f}); break;
        case Action::TiltSelection:    TurnSelected({1.0f, 0.0f, 0.0f}); break;
        case Action::Undo:             UndoRedo(true); break;
        case Action::Redo:             UndoRedo(false); break;
        case Action::Cut:              CopySelected(); DeleteSelected(); break;
        case Action::Copy:             CopySelected(); break;
        case Action::Paste:            Paste(entt::null); break;
        case Action::PasteInto:        Paste(Selected()); break;
        case Action::Duplicate:        DuplicateSelected(); break;
        case Action::Delete:           DeleteSelected(); break;
        case Action::SelectAll: {
            World& w = ActiveWorld();
            std::vector<uint64_t> all;
            for (const entt::entity e : w.GetChildren(w.GetWorkspace())) {
                const auto* part = w.Registry().try_get<PartComponent>(e);
                if ((!part || !part->locked) && !w.Registry().all_of<TerrainComponent>(e)) all.push_back(w.GetUuid(e));
            }
            m_selection.Set(all);
            break;
        }
        case Action::Group:            GroupSelected(); break;
        case Action::Ungroup:          UngroupSelected(); break;
        case Action::Rename:           m_renaming = ActiveWorld().GetUuid(Selected()); m_renameFocus = true; m_explorerSeen = 0; break;
        case Action::FocusSelection:   FocusSelected(); break;
        case Action::Play:             if (m_isPlaying) ExitPlayMode(); else EnterPlayMode(); break;
        case Action::Stop:             ExitPlayMode(); break;
        case Action::Save:             SaveScene(); break;
        case Action::SaveAs:           m_openSaveAs = true; break;
        case Action::CommandPalette:   m_openPalette = true; break;
        case Action::Settings:         m_showSettings = !m_showSettings; break;
        case Action::ReloadUi:         m_ui.ReloadAll(ActiveWorld()); break;
        case Action::Performance:      m_showPerformance = !m_showPerformance; break;
        case Action::DragRotate: case Action::DragTilt: case Action::Count: break; // See UpdateSurfaceDrag
    }
}

void StudioApp::HandleShortcuts() {
    // Letters belong to the text field while typing, to the camera while flying, and to the game
    // while playing. In a drag, only the drag's own keys count.
    if (m_rebinding >= 0 || m_isFlying || m_drag.kind != DragKind::None || m_stroke.IsActive() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) return;
    const bool typing = ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive();
    for (int i = 0; i < Keybinds::kCount; ++i) {
        const Action action = static_cast<Action>(i);
        if (action == Action::DragRotate || action == Action::DragTilt) continue;
        if (m_isPlaying && action != Action::Play && action != Action::Stop && action != Action::ReloadUi) continue;
        if (action == Action::Save && m_scriptEditorFocused && m_activeFile >= 0) continue; // Saves the file, see the Script Editor
        if (!m_keys.IsPressed(action, typing)) continue;
        if (!m_vfxStudio.TakeShortcut(action)) RunAction(action);
        return; // One per frame
    }
}

// -----------------------------------------------------------------------------
// Commands
// -----------------------------------------------------------------------------

void StudioApp::Select(entt::entity entity) {
    World& w = ActiveWorld();
    if (!w.IsValid(entity)) { m_selection.Clear(); return; }
    m_selection.Set(w.GetUuid(entity));
    const ClassType cls = w.Registry().get<InstanceComponent>(entity).classType;
    if (cls == ClassType::Script || cls == ClassType::ModuleScript) { m_activeScript = entity; m_activeFile = -1; }
}

const CollabUser* StudioApp::AnyLockedByTeammate(const std::vector<entt::entity>& roots) const {
    if (m_isPlaying || !m_collab.IsLive()) return nullptr;
    for (const entt::entity e : roots) if (const CollabUser* user = m_collab.SubtreeLockedByOther(m_editWorld.GetUuid(e))) return user;
    return nullptr;
}

entt::entity StudioApp::ParentFor(ClassType type, entt::entity wanted) {
    World& w = ActiveWorld();
    if (type == ClassType::ScreenGui) return w.GetStarterGui();
    if (type == ClassType::Terrain) return w.GetWorkspace();
    if (!w.IsValid(wanted) || wanted == w.GetDataModel() || wanted == w.GetLighting() || wanted == w.GetStarterGui() ||
        (wanted == w.GetSoundService() && type != ClassType::Sound)) return w.GetWorkspace();
    return wanted;
}

void StudioApp::InsertEntity(ClassType type, entt::entity parent) {
    World& w = ActiveWorld();
    parent = ParentFor(type, parent);
    if (const entt::entity terrain = type == ClassType::Terrain ? FindTerrain(w) : entt::null; terrain != entt::null) {
        Select(terrain);
        ShowPill("There is already a Terrain");
        return;
    }
    RecordEdit((std::string("Insert ") + ClassTypeToString(type)).c_str(), [&] {
        const entt::entity e = w.CreateInstance(type, ClassTypeToString(type), parent);
        m_undo.TrackCreated(w.GetUuid(e));
        const bool hasBody = type == ClassType::Part || type == ClassType::MeshPart;
        if (hasBody || type == ClassType::PointLight || type == ClassType::SpotLight || type == ClassType::AreaLight || type == ClassType::EmissiveLight || type == ClassType::VfxSystem || type == ClassType::Sound) {
            if (!hasBody && w.Registry().any_of<PartComponent, MeshPartComponent>(parent)) {
                w.Registry().get<TransformComponent>(e).position = glm::vec3(0.0f); // Attached to it
                w.MarkTransformDirty(e);
            } else {
                // On whatever is in the middle of the view, or a few studs ahead
                glm::vec3 at = m_camera.position + m_camera.GetForward() * 9.0f;
                at.y = std::max(at.y, 0.0f);
                const auto hit = RaycastScene(w, {m_camera.position, m_camera.GetForward()}, CollectObstacles(w, {e}, GetMeshBounds()));
                OrientedBox box;
                if (hit && hit->distance < 60.0f && hasBody && GetInstanceBox(w, e, GetMeshBounds(), box)) {
                    const glm::vec3 originFromCenter = glm::vec3(w.GetWorldMatrix(e)[3]) - box.center;
                    at = PlaceInScene(w, box, glm::vec3(0.0f), *hit, m_moveSnap).center + originFromCenter;
                } else if (type == ClassType::Part) {
                    at.y = std::max(at.y, 0.5f);
                }
                if (const TerrainSurface ground = GetTerrainSurface(w); ground && ground.Contains(at.x, at.z)) at.y = std::max(at.y, ground.HeightAt(at.x, at.z));
                w.SetWorldTransform(e, at, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
            }
            if (type == ClassType::MeshPart) {
                w.Registry().get<AnimatorComponent>(e).currentClip = "Idle";
                m_anim.Update(w, 0.0f);
            }
            if (m_isPlaying && hasBody) m_physics.SyncEntityHierarchy(w, e);
        }
        Select(e);
    });
}

void StudioApp::DeleteSelected() {
    World& w = ActiveWorld();
    const std::vector<entt::entity> roots = m_selection.Roots(w);
    if (roots.empty()) return;
    if (const CollabUser* user = AnyLockedByTeammate(roots)) {
        Logger::Warn("Not deleted: " + user->name + " is editing it.");
        ShowPill(user->name + " is editing that");
        return;
    }
    RecordEdit("Delete", [&] {
        std::function<void(entt::entity)> stopRuntime = [&](entt::entity e) {
            for (const entt::entity c : w.GetChildren(e)) stopRuntime(c);
            if (m_isPlaying) m_physics.SyncEntityDestroyed(e);
            m_audio.Stop(w, e);
        };
        for (const entt::entity root : roots) {
            m_undo.Track(w, w.GetUuid(root), true);
            stopRuntime(root);
            w.DestroyEntity(root);
        }
        if (!w.IsValid(m_activeScript)) m_activeScript = entt::null;
        m_selection.Clear();
    });
}

void StudioApp::DuplicateSelected() {
    World& w = ActiveWorld();
    std::vector<entt::entity> roots = m_selection.Roots(w);
    if (std::erase_if(roots, [&](entt::entity e) { return w.Registry().all_of<TerrainComponent>(e); })) ShowPill("There can only be one Terrain");
    if (roots.empty()) return;
    RecordEdit("Duplicate", [&] {
        std::vector<uint64_t> copies;
        for (const entt::entity root : roots) {
            const entt::entity copy = w.CloneEntity(root, w.Registry().get<HierarchyComponent>(root).parent);
            if (!w.IsValid(copy)) continue;
            if (m_isPlaying) m_physics.SyncEntityHierarchy(w, copy);
            m_undo.TrackCreated(w.GetUuid(copy));
            copies.push_back(w.GetUuid(copy));
        }
        m_selection.Set(copies);
    });
}

void StudioApp::CopySelected() {
    World& w = ActiveWorld();
    const std::vector<entt::entity> roots = m_selection.Roots(w);
    if (roots.empty()) return;
    m_clipboard.clear();
    for (const entt::entity root : roots) {
        m_clipboard.push_back({SceneSync::DescribeSubtree(w, w.GetUuid(root)), w.GetWorldMatrix(root), w.GetUuid(w.Registry().get<HierarchyComponent>(root).parent)});
    }
    ShowPill("Copied " + std::to_string(roots.size()) + " Instance" + Plural(roots.size()));
}

void StudioApp::Paste(entt::entity into) {
    World& w = ActiveWorld();
    if (m_clipboard.empty()) return;
    RecordEdit("Paste", [&] {
        std::vector<uint64_t> pasted;
        for (const ClipboardItem& item : m_clipboard) {
            if (!item.instances.empty() && item.instances.front().className == "Terrain" && FindTerrain(w) != entt::null) { ShowPill("There can only be one Terrain"); continue; }
            std::unordered_map<uint64_t, entt::entity> created; // By the UUID of the original
            entt::entity root = entt::null;
            for (const SceneOp& op : item.instances) {
                const auto type = InstanceClassFromString(op.className);
                if (!type) continue;
                const auto known = created.find(op.parent);
                if (root != entt::null && known == created.end()) continue;
                const entt::entity parent = root == entt::null ? ParentFor(*type, w.IsValid(into) ? into : w.FindByUuid(item.parent)) : known->second;
                const entt::entity e = w.CreateInstance(*type, op.className, parent);
                for (const auto& [key, json] : op.properties) {
                    JsonValue value;
                    if (JsonParser(json).Parse(value)) ApplyInstanceProperty(w, e, key, value);
                }
                created[op.uuid] = e;
                if (root == entt::null) root = e;
            }
            if (root == entt::null) continue;
            w.SetWorldTransform(root, glm::vec3(item.world[3]), glm::normalize(glm::quat_cast(glm::mat3(item.world))));
            if (m_isPlaying) m_physics.SyncEntityHierarchy(w, root);
            m_undo.TrackCreated(w.GetUuid(root));
            pasted.push_back(w.GetUuid(root));
        }
        m_selection.Set(pasted);
        m_anim.Update(w, 0.0f);
    });
}

void StudioApp::GroupSelected() {
    World& w = ActiveWorld();
    std::vector<entt::entity> roots = m_selection.Roots(w);
    if (std::erase_if(roots, [&](entt::entity e) { return w.Registry().all_of<TerrainComponent>(e); })) ShowPill("The Terrain stays in the Workspace");
    if (roots.empty()) return;
    if (const CollabUser* user = AnyLockedByTeammate(roots)) { ShowPill(user->name + " is editing that"); return; }
    RecordEdit("Group", [&] {
        const entt::entity folder = w.CreateInstance(ClassType::Folder, "Group", w.Registry().get<HierarchyComponent>(roots.back()).parent);
        m_undo.TrackCreated(w.GetUuid(folder));
        if (const auto box = GetBoundingBox(w, roots, GetMeshBounds())) w.SetWorldTransform(folder, box->center, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        for (const entt::entity root : roots) {
            m_undo.Track(w, w.GetUuid(root));
            w.SetParent(root, folder, true);
            if (m_isPlaying) m_physics.SyncEntityHierarchy(w, root);
        }
        m_explorerOpen[w.GetUuid(folder)] = true;
        Select(folder);
    });
}

void StudioApp::UngroupSelected() {
    World& w = ActiveWorld();
    std::vector<entt::entity> groups;
    for (const entt::entity e : m_selection.Roots(w)) if (w.Registry().get<InstanceComponent>(e).classType == ClassType::Folder) groups.push_back(e);
    if (groups.empty()) { ShowPill("Select a Folder to ungroup"); return; }
    if (const CollabUser* user = AnyLockedByTeammate(groups)) { ShowPill(user->name + " is editing that"); return; }
    RecordEdit("Ungroup", [&] {
        std::vector<uint64_t> freed;
        for (const entt::entity group : groups) {
            m_undo.Track(w, w.GetUuid(group));
            const std::vector<entt::entity> children = w.GetChildren(group);
            for (const entt::entity child : children) m_undo.Track(w, w.GetUuid(child));
            for (const entt::entity child : children) {
                w.SetParent(child, w.Registry().get<HierarchyComponent>(group).parent, true);
                w.MoveBefore(child, group);
                if (m_isPlaying) m_physics.SyncEntityHierarchy(w, child);
                freed.push_back(w.GetUuid(child));
            }
            w.DestroyEntity(group);
        }
        m_selection.Set(freed);
    });
}

void StudioApp::ReparentSelected(entt::entity parent) {
    World& w = ActiveWorld();
    std::vector<entt::entity> roots = m_selection.Roots(w);
    std::erase_if(roots, [&](entt::entity e) { return w.IsDescendantOf(parent, e) || w.Registry().get<HierarchyComponent>(e).parent == parent; });
    if (parent != w.GetWorkspace() && std::erase_if(roots, [&](entt::entity e) { return w.Registry().all_of<TerrainComponent>(e); })) ShowPill("The Terrain stays in the Workspace");
    if (roots.empty()) return;
    if (const CollabUser* user = AnyLockedByTeammate(roots)) { Logger::Warn("Not moved: " + user->name + " is editing it."); return; }
    RecordEdit("Move to another parent", [&] {
        for (const entt::entity e : roots) {
            m_undo.Track(w, w.GetUuid(e));
            if (w.SetParent(e, parent, true) && m_isPlaying) m_physics.SyncEntityHierarchy(w, e);
        }
    });
    m_explorerOpen[w.GetUuid(parent)] = true;
}

void StudioApp::RenameEntity(entt::entity entity, const std::string& name) {
    World& w = ActiveWorld();
    if (!w.IsValid(entity) || w.IsProtectedService(entity) || name.empty() || LockedByTeammate(entity)) return;
    RecordEdit("Rename", [&] {
        m_undo.Track(w, w.GetUuid(entity));
        w.Registry().get<InstanceComponent>(entity).name = name;
    });
}

void StudioApp::TurnSelected(const glm::vec3& axis) {
    World& w = ActiveWorld();
    const std::vector<entt::entity> roots = m_selection.Roots(w);
    const auto box = GetBoundingBox(w, roots, GetMeshBounds());
    if (!box) return;
    if (const CollabUser* user = AnyLockedByTeammate(roots)) { ShowPill(user->name + " is editing that"); return; }
    RecordEdit("Turn", [&] {
        const glm::quat turn = glm::angleAxis(glm::half_pi<float>(), axis);
        for (const entt::entity e : roots) {
            m_undo.Track(w, w.GetUuid(e));
            const glm::mat4 m = w.GetWorldMatrix(e);
            w.SetWorldTransform(e, box->center + turn * (glm::vec3(m[3]) - box->center), turn * glm::normalize(glm::quat_cast(glm::mat3(m))));
            if (m_isPlaying) m_physics.SyncEntityTransform(w, e);
        }
    });
}

void StudioApp::FocusSelected() {
    World& w = ActiveWorld();
    const std::vector<entt::entity> selected = m_selection.Entities(w);
    if (selected.empty()) return;
    if (const auto box = GetBoundingBox(w, selected, GetMeshBounds())) {
        const float distance = glm::length(box->half) / std::tan(glm::radians(m_camera.fovDeg) * 0.5f) * 1.25f;
        m_camera.FocusOn(box->center, std::clamp(distance, 3.0f, 300.0f));
    } else if (const auto* terrain = w.Registry().try_get<TerrainComponent>(Selected())) {
        const glm::vec3 middle(w.GetWorldMatrix(Selected())[3]);
        m_camera.FocusOn({middle.x, TerrainSurface(*terrain, middle).HeightAt(middle.x, middle.z), middle.z}, terrain->worldSize * 0.55f);
    } else {
        m_camera.FocusOn(glm::vec3(w.GetWorldMatrix(Selected())[3]));
    }
}

} // namespace velvet
