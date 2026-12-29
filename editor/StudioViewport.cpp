// StudioApp: the 3D view. Camera input, selecting, dragging parts over surfaces, and the handles.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui_internal.h>

#include "engine/render/RenderStats.hpp"
#include "engine/core/Log.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

constexpr float kDragStart = 4.0f;    // Pixels the mouse moves before a click becomes a drag
constexpr float kHandleRadius = 7.0f;
constexpr float kNear = 0.05f;

ImVec2 operator+(ImVec2 a, ImVec2 b) { return {a.x + b.x, a.y + b.y}; }
ImVec2 operator-(ImVec2 a, ImVec2 b) { return {a.x - b.x, a.y - b.y}; }
float Length(ImVec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

glm::mat4 Rigid(const glm::vec3& position, const glm::quat& rotation) { return glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation); }
glm::quat RotationOf(const glm::mat4& m) { return glm::normalize(glm::quat_cast(glm::mat3(m))); }

// Drags leave numbers like 0.50000012 behind
glm::vec3 Tidy(const glm::vec3& v) { return glm::round(v * 10000.0f) / 10000.0f; }

glm::vec3 Corner(const OrientedBox& box, int i) {
    return box.center + box.rotation * (box.half * glm::vec3(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f));
}

} // namespace

// Screen position of a point, or nothing if it is behind the camera
static std::optional<ImVec2> ToScreen(const glm::mat4& viewProj, ImVec2 min, ImVec2 size, const glm::vec3& point) {
    const glm::vec4 clip = viewProj * glm::vec4(point, 1.0f);
    if (clip.w < kNear) return std::nullopt;
    return ImVec2(min.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x, min.y + (0.5f - clip.y / clip.w * 0.5f) * size.y);
}

static void DrawBoxLines(ImDrawList* draw, const glm::mat4& viewProj, ImVec2 min, ImVec2 size, const OrientedBox& box, ImU32 color, float width) {
    for (int i = 0; i < 8; ++i) for (const int bit : {1, 2, 4}) {
        if (i & bit) continue;
        glm::vec4 a = viewProj * glm::vec4(Corner(box, i), 1.0f), b = viewProj * glm::vec4(Corner(box, i | bit), 1.0f);
        if (a.w < kNear && b.w < kNear) continue;
        if (a.w < kNear) a = glm::mix(a, b, (kNear - a.w) / (b.w - a.w)); // Cut off what is behind the camera
        else if (b.w < kNear) b = glm::mix(b, a, (kNear - b.w) / (a.w - b.w));
        auto screen = [&](const glm::vec4& c) { return ImVec2(min.x + (c.x / c.w * 0.5f + 0.5f) * size.x, min.y + (0.5f - c.y / c.w * 0.5f) * size.y); };
        draw->AddLine(screen(a), screen(b), color, width);
    }
}

// -----------------------------------------------------------------------------
// Camera
// -----------------------------------------------------------------------------

void StudioApp::UpdateCameraInput(bool lockedCursor) {
    // Once a Play Mode script drives workspace.CurrentCamera, yield camera & RMB completely to the game.
    if (m_isPlaying && m_scriptMovedCamera) {
        m_isFlying = false;
        m_panning = false;
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    auto down = [](ImGuiKey key) { return ImGui::IsKeyDown(key) ? 1.0f : 0.0f; };

    if (m_viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !lockedCursor && m_drag.kind == DragKind::None) {
        m_isFlying = true;
        m_rightPressed = io.MousePos;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) || lockedCursor) {
        // A right-click that did not turn the camera opens the menu
        if (m_isFlying && !m_isPlaying && m_viewportHovered && Length(io.MousePos - m_rightPressed) < kDragStart && m_rightPressed.x >= 0.0f) m_viewMenu = true;
        m_isFlying = false;
    }

    if (m_isFlying) {
        if (Length(io.MousePos - m_rightPressed) >= kDragStart) m_rightPressed.x = -1.0f; // Not a click any more
        m_camera.Look(io.MouseDelta.x, io.MouseDelta.y);
        const float forward = down(ImGuiKey_W) - down(ImGuiKey_S), right = down(ImGuiKey_D) - down(ImGuiKey_A), up = down(ImGuiKey_E) - down(ImGuiKey_Q);
        if (forward != 0.0f || right != 0.0f || up != 0.0f) m_rightPressed.x = -1.0f;
        m_camera.Fly(forward, right, up, io.KeyShift);
        if (io.MouseWheel != 0.0f) {
            m_camera.AdjustSpeed(io.MouseWheel);
            char text[48];
            std::snprintf(text, sizeof(text), "Fly speed %.1f", m_camera.moveSpeed);
            ShowPill(text);
        }
        return;
    }
    if (m_isPlaying) return; // The wheel belongs to the game

    // Zoom and pan go faster the farther away things are
    if (m_viewportHovered && (io.MouseWheel != 0.0f || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        World& w = ActiveWorld();
        const Ray center{m_camera.position, m_camera.GetForward()};
        const auto hit = RaycastScene(w, center, CollectObstacles(w, {}, GetMeshBounds()));
        m_viewDistance = std::clamp(hit ? hit->distance : 25.0f, 2.0f, 150.0f);
    }
    if (m_viewportHovered && io.MouseWheel != 0.0f) {
        const float aspect = m_lastViewportSize.x / std::max(m_lastViewportSize.y, 1.0f);
        const Ray ray = RayAt({m_lastViewportMin, m_lastViewportSize, m_camera.GetViewMatrix(), m_camera.GetProjectionMatrix(aspect)}, io.MousePos);
        m_camera.Slide(ray.direction * (io.MouseWheel * std::max(m_viewDistance * 0.14f, 0.6f)));
    }
    if (m_viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) m_panning = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) m_panning = false;
    if (m_panning) {
        const float perPixel = 2.0f * m_viewDistance * std::tan(glm::radians(m_camera.fovDeg) * 0.5f) / std::max(m_lastViewportSize.y, 1.0f);
        m_camera.Slide((m_camera.GetUp() * io.MouseDelta.y - m_camera.GetRight() * io.MouseDelta.x) * perPixel);
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
}

Ray StudioApp::RayAt(const ViewRect& rect, ImVec2 point) {
    const glm::vec2 ndc((point.x - rect.min.x) / rect.size.x * 2.0f - 1.0f, 1.0f - (point.y - rect.min.y) / rect.size.y * 2.0f);
    const glm::mat4 inverse = glm::inverse(rect.proj * rect.view);
    glm::vec4 from = inverse * glm::vec4(ndc, -1.0f, 1.0f), to = inverse * glm::vec4(ndc, 1.0f, 1.0f);
    from /= from.w;
    to /= to.w;
    return {glm::vec3(from), glm::normalize(glm::vec3(to) - glm::vec3(from))};
}

entt::entity StudioApp::PickEntity(const ViewRect& rect) const {
    const ImVec2 at = ImGui::GetIO().MousePos - rect.min;
    if (at.x < 0.0f || at.y < 0.0f || at.x >= rect.size.x || at.y >= rect.size.y) return entt::null;
    const uint32_t id = m_viewportFbo.ReadEntityIdAtPixel(static_cast<int>(at.x), static_cast<int>(rect.size.y) - 1 - static_cast<int>(at.y));
    const auto e = static_cast<entt::entity>(id - 1u);
    return id != 0 && m_editWorld.IsValid(e) ? e : entt::null;
}

// -----------------------------------------------------------------------------
// Drags. Each one is a single undo step, recorded when the mouse is let go.
// -----------------------------------------------------------------------------

void StudioApp::BeginDrag(const char* name, bool wholeSubtrees) {
    EndPropertyEdit();
    World& w = m_editWorld;
    m_drag.items.clear();
    m_drag.moving.clear();
    m_drag.bodies.clear();
    m_undo.Begin(name, m_selection.Uuids());
    std::function<void(entt::entity, bool)> add = [&](entt::entity e, bool isRoot) {
        m_drag.moving.insert(e);
        const auto& reg = w.Registry();
        if (isRoot || wholeSubtrees) {
            m_drag.items.push_back({w.GetUuid(e), w.GetWorldMatrix(e), reg.get<TransformComponent>(e).size, isRoot, reg.all_of<PartComponent>(e)});
            m_undo.Track(w, w.GetUuid(e));
        }
        OrientedBox box;
        if (reg.all_of<PartComponent>(e) && GetInstanceBox(w, e, GetMeshBounds(), box)) m_drag.bodies.push_back(box);
        for (const entt::entity child : w.GetChildren(e)) add(child, false);
    };
    const std::vector<entt::entity> roots = m_selection.Roots(w);
    for (const entt::entity root : roots) add(root, true);
    m_drag.start = m_drag.now = GetBoundingBox(w, roots, GetMeshBounds()).value_or(OrientedBox{glm::vec3(w.GetWorldMatrix(roots.back())[3])});
}

void StudioApp::EndDrag(bool keep) {
    if (IsTransforming()) {
        if (keep) m_undo.Commit(m_editWorld, m_selection.Uuids());
        else m_undo.Cancel(m_editWorld);
    }
    const bool released = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
    m_drag = {};
    if (!released) m_drag.kind = DragKind::Cancelled; // Nothing new until the button is up
}

// From where things were at the start of the drag, not from the last frame: no rounding errors add up
void StudioApp::MoveDragged(const glm::mat4& delta) {
    for (const DragItem& item : m_drag.items) {
        const entt::entity e = item.isRoot ? m_editWorld.FindByUuid(item.uuid) : entt::null;
        if (e == entt::null) continue;
        const glm::mat4 m = delta * item.world;
        m_editWorld.SetWorldTransform(e, Tidy(glm::vec3(m[3])), RotationOf(m));
    }
}

void StudioApp::UpdateSurfaceDrag(const Ray& ray) {
    World& w = m_editWorld;
    auto turn = [&](const glm::vec3& axis) { m_drag.turned = glm::normalize(glm::angleAxis(glm::half_pi<float>(), axis) * m_drag.turned); };
    if (m_keys.IsPressed(Action::DragRotate, false)) turn({0.0f, 1.0f, 0.0f});
    if (m_keys.IsPressed(Action::DragTilt, false)) turn({1.0f, 0.0f, 0.0f});
    OrientedBox turned = m_drag.start;
    turned.rotation = m_drag.turned * m_drag.start.rotation;

    std::vector<BuildObstacle> obstacles = CollectObstacles(w, m_drag.moving, GetMeshBounds());
    auto hit = RaycastScene(w, ray, obstacles);
    if (hit && hit->distance > 600.0f) hit.reset();
    if (!hit && ray.direction.y < -0.02f && ray.origin.y > 0.0f && ray.origin.y / -ray.direction.y < 600.0f) { // The ground, where there is no baseplate
        hit = SurfaceHit{entt::null, ray.origin - ray.direction * (ray.origin.y / ray.direction.y), {0, 1, 0}, OrientedBox{{0, 0, 0}, {1, 0, 0, 0}, {0, 0, 0}}, 0.0f};
    }
    OrientedBox box;
    if (hit) {
        box = PlaceInScene(w, turned, m_drag.grabbed, *hit, MoveStep());
    } else { // The sky: keep the distance
        box = turned;
        box.center = ray.origin + ray.direction * m_drag.distance - box.rotation * m_drag.grabbed;
        for (int i = 0; i < 3; ++i) box.center[i] = SnapTo(box.center[i], MoveStep());
    }

    const glm::mat4 fromStart = glm::inverse(m_drag.start.Matrix());
    if (m_collisions) {
        const glm::mat4 delta = Rigid(box.center, box.rotation) * fromStart;
        std::vector<OrientedBox> bodies = m_drag.bodies;
        for (OrientedBox& b : bodies) { const glm::mat4 m = delta * b.Matrix(); b.center = glm::vec3(m[3]); b.rotation = RotationOf(m); }
        const float reach = glm::length(box.half) * 2.0f + 1.0f;
        std::erase_if(obstacles, [&](const BuildObstacle& o) { return glm::distance(o.box.center, box.center) > reach + glm::length(o.box.half); });
        glm::vec3 push(0.0f);
        if (!PushOut(bodies, obstacles, push)) return; // No room there: stays where it was
        box.center += push;
    }
    m_drag.now = box;
    MoveDragged(Rigid(box.center, box.rotation) * fromStart);
}

void StudioApp::UpdateFaceDrag(const Ray& ray) {
    World& w = m_editWorld;
    const OrientedBox& start = m_drag.start;
    const glm::vec3 axis = start.Axes()[m_drag.axis];
    const auto along = ClosestOnAxis(ray, start.center, axis);
    if (!along) return;
    const bool both = ImGui::GetIO().KeyCtrl;
    const float pull = (*along - m_drag.along) * m_drag.sign;
    const OrientedBox box = PullFace(start, m_drag.axis, m_drag.sign, pull, both, MoveStep());
    m_drag.now = box;

    if (m_drag.single) {
        const DragItem& item = m_drag.items.front();
        const entt::entity e = w.FindByUuid(item.uuid);
        if (e == entt::null) return;
        glm::vec3 size = item.size;
        size[m_drag.axis] *= box.half[m_drag.axis] / start.half[m_drag.axis];
        size[m_drag.axis] = std::round(size[m_drag.axis] * 10000.0f) / 10000.0f;
        // The box center is not the origin of every mesh
        const glm::quat rotation = RotationOf(item.world);
        glm::vec3 fromCenter = glm::inverse(rotation) * (glm::vec3(item.world[3]) - start.center);
        fromCenter[m_drag.axis] *= box.half[m_drag.axis] / start.half[m_drag.axis];
        w.Registry().get<TransformComponent>(e).size = size;
        w.SetWorldTransform(e, Tidy(box.center + rotation * fromCenter), rotation);
        for (const DragItem& child : m_drag.items) { // Parts inside it stay where they are
            const entt::entity c = !child.isRoot && child.hasSize ? w.FindByUuid(child.uuid) : entt::null;
            if (c != entt::null && w.Registry().get<HierarchyComponent>(c).parent == e) w.SetWorldTransform(c, glm::vec3(child.world[3]), RotationOf(child.world));
        }
        return;
    }
    // Several parts: everything grows by the same factor, away from the opposite face
    const float factor = std::max(box.half[m_drag.axis] / start.half[m_drag.axis], 0.01f);
    const glm::vec3 anchor = both ? start.center : start.center - axis * (m_drag.sign * start.half[m_drag.axis]);
    for (const DragItem& item : m_drag.items) {
        const entt::entity e = w.FindByUuid(item.uuid);
        if (e == entt::null) continue;
        if (item.hasSize) w.Registry().get<TransformComponent>(e).size = glm::max(item.size * factor, glm::vec3(0.01f));
        w.SetWorldTransform(e, anchor + (glm::vec3(item.world[3]) - anchor) * factor, RotationOf(item.world));
    }
    m_drag.now.half = start.half * factor;
    m_drag.now.center = anchor + (start.center - anchor) * factor;
}

void StudioApp::SelectInMarquee(const ViewRect& rect, ImVec2 from, ImVec2 to) {
    World& w = m_editWorld;
    const ImVec2 low(std::min(from.x, to.x), std::min(from.y, to.y)), high(std::max(from.x, to.x), std::max(from.y, to.y));
    const glm::mat4 viewProj = rect.proj * rect.view;
    std::vector<uint64_t> found;
    if (m_drag.adding) found = m_selection.Uuids();
    for (const BuildObstacle& o : CollectObstacles(w, {}, GetMeshBounds())) {
        if (w.Registry().get<PartComponent>(o.entity).locked) continue;
        // At least half of it has to be inside, so the floor behind the parts is not picked too
        ImVec2 partLow(FLT_MAX, FLT_MAX), partHigh(-FLT_MAX, -FLT_MAX);
        bool visible = true;
        for (int i = 0; i < 8 && visible; ++i) {
            const auto p = ToScreen(viewProj, rect.min, rect.size, Corner(o.box, i));
            visible = p.has_value();
            if (!visible) break;
            partLow = ImVec2(std::min(partLow.x, p->x), std::min(partLow.y, p->y));
            partHigh = ImVec2(std::max(partHigh.x, p->x), std::max(partHigh.y, p->y));
        }
        if (!visible) continue;
        const float width = std::min(partHigh.x, high.x) - std::max(partLow.x, low.x), height = std::min(partHigh.y, high.y) - std::max(partLow.y, low.y);
        if (width > 0.0f && height > 0.0f && width * height >= 0.5f * (partHigh.x - partLow.x) * (partHigh.y - partLow.y)) found.push_back(w.GetUuid(o.entity));
    }
    m_selection.Set(found);
}

// -----------------------------------------------------------------------------
// Selecting and tools
// -----------------------------------------------------------------------------

void StudioApp::UpdateBuildTools(const ViewRect& rect, float dt) {
    World& w = m_editWorld;
    const ImGuiIO& io = ImGui::GetIO();
    const Ray ray = RayAt(rect, ImGui::GetIO().MousePos);

    if (m_drag.kind == DragKind::Cancelled && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_drag = {};
    if (IsBrushing()) { UpdateBrush(dt); return; }
    if (m_drag.kind != DragKind::None && m_drag.kind != DragKind::Cancelled) {
        ImGui::SetKeyOwner(ImGuiMod_Alt, ImGui::GetID("ViewDrag")); // Alt skips snapping here and must not open the menu bar
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) EndDrag(false);
    }
    // A teammate may have deleted what is being dragged
    if (IsTransforming() && std::none_of(m_drag.items.begin(), m_drag.items.end(), [&](const DragItem& i) { return w.FindByUuid(i.uuid) != entt::null; })) EndDrag(true);

    DrawSelectionBoxes(rect);
    if (m_tool == Tool::Move || m_tool == Tool::Rotate) DrawMoveRotateGizmo(rect);
    if (m_tool == Tool::Scale) DrawFaceHandles(rect);

    // Press: remember what is under the mouse
    if (m_drag.kind == DragKind::None && m_viewportHovered && !m_isFlying && !m_panning && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        entt::entity e = PickEntity(rect);
        const auto* part = e != entt::null ? w.Registry().try_get<PartComponent>(e) : nullptr;
        if ((part && part->locked) || (e != entt::null && w.Registry().all_of<TerrainComponent>(e))) e = entt::null; // Like empty space
        m_drag = {};
        m_drag.kind = DragKind::Pending;
        m_drag.from = io.MousePos;
        m_drag.adding = io.KeyShift || io.KeyCtrl;
        m_drag.pressed = w.GetUuid(e);
        if (e != entt::null) {
            // Something it is inside of may be selected, e.g. its group
            for (entt::entity p = e; p != entt::null && !w.IsProtectedService(p) && !m_drag.wasSelected; p = w.Registry().get<HierarchyComponent>(p).parent) m_drag.wasSelected = m_selection.Contains(w.GetUuid(p));
            if (!m_drag.wasSelected) { if (m_drag.adding) m_selection.Add(m_drag.pressed); else Select(e); }
        }
    }

    // Moved far enough: a drag of parts, or a selection box
    if (m_drag.kind == DragKind::Pending && Length(io.MousePos - m_drag.from) >= kDragStart) {
        const std::vector<entt::entity> roots = m_selection.Roots(w);
        if (m_drag.pressed == 0) {
            m_drag.kind = DragKind::Marquee;
        } else if (const CollabUser* user = AnyLockedByTeammate(roots)) {
            ShowPill(user->name + " is editing that");
            EndDrag(false);
        } else if (const entt::entity pressed = w.FindByUuid(m_drag.pressed); pressed != entt::null && !roots.empty()) {
            // Where the mouse holds it: the point it was pressed at
            const Ray pressRay = RayAt(rect, m_drag.from);
            OrientedBox pressedBox;
            glm::vec3 normal;
            GetInstanceBox(w, pressed, GetMeshBounds(), pressedBox);
            if (!RaycastBox(pressRay, pressedBox, m_drag.distance, normal)) m_drag.distance = glm::distance(pressRay.origin, pressedBox.center);
            BeginDrag("Drag", false);
            m_drag.kind = DragKind::Surface;
            m_drag.grabbed = glm::inverse(m_drag.start.rotation) * (pressRay.origin + pressRay.direction * m_drag.distance - m_drag.start.center);
            m_drag.grabbed = glm::clamp(m_drag.grabbed, -m_drag.start.half, m_drag.start.half);
        } else {
            EndDrag(false);
        }
    }
    if (m_drag.kind == DragKind::Surface) { UpdateSurfaceDrag(ray); ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
    if (m_drag.kind == DragKind::Marquee) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 to = io.MousePos;
        const ImVec2 low(std::min(m_drag.from.x, to.x), std::min(m_drag.from.y, to.y)), high(std::max(m_drag.from.x, to.x), std::max(m_drag.from.y, to.y));
        draw->AddRectFilled(low, high, ImGui::GetColorU32(ImGuiCol_CheckMark, 0.15f));
        draw->AddRect(low, high, ImGui::GetColorU32(ImGuiCol_CheckMark), 0.0f, 0, 1.0f);
    }

    // Let go
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && m_drag.kind != DragKind::None) {
        if (m_drag.kind == DragKind::Marquee) SelectInMarquee(rect, m_drag.from, io.MousePos);
        if (m_drag.kind == DragKind::Pending) { // A click
            const entt::entity e = w.FindByUuid(m_drag.pressed);
            if (e == entt::null) { if (!m_drag.adding) m_selection.Clear(); }
            else if (m_drag.wasSelected) { if (m_drag.adding) m_selection.Toggle(m_drag.pressed); else Select(e); }
        }
        EndDrag(true);
    }
}

void StudioApp::DrawSelectionBoxes(const ViewRect& rect) {
    World& w = m_editWorld;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const glm::mat4 viewProj = rect.proj * rect.view;
    const ImU32 color = ImGui::GetColorU32(ImGuiCol_CheckMark);
    draw->PushClipRect(rect.min, rect.min + rect.size, true);
    int drawn = 0;
    for (const entt::entity e : m_selection.Entities(w)) {
        if (++drawn > 200) break;
        if (w.IsProtectedService(e)) continue;
        if (const auto box = GetBoundingBox(w, {e}, GetMeshBounds())) DrawBoxLines(draw, viewProj, rect.min, rect.size, *box, color, 1.6f);
        else if (const auto* terrain = w.Registry().try_get<TerrainComponent>(e)) {
            const glm::vec3 half = glm::vec3(terrain->worldSize, terrain->maxHeight, terrain->worldSize) * 0.5f;
            DrawBoxLines(draw, viewProj, rect.min, rect.size, {glm::vec3(w.GetWorldMatrix(e)[3]) + glm::vec3(0.0f, half.y, 0.0f), {1.0f, 0.0f, 0.0f, 0.0f}, half}, color, 1.6f);
        }
    }
    draw->PopClipRect();
}

void StudioApp::DrawMoveRotateGizmo(const ViewRect& rect) {
    World& w = m_editWorld;
    const std::vector<entt::entity> roots = m_selection.Roots(w);
    const auto box = GetBoundingBox(w, roots, GetMeshBounds());
    const bool canUse = box && !AnyLockedByTeammate(roots) && m_drag.kind != DragKind::Surface && m_drag.kind != DragKind::Marquee && m_drag.kind != DragKind::Cancelled;
    ImGuizmo::Enable(canUse); // Off also ends a drag
    if (!canUse) return;

    const ImGuizmo::OPERATION operation = m_tool == Tool::Move ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE;
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(rect.min.x, rect.min.y, rect.size.x, rect.size.y);
    if (m_drag.kind != DragKind::Gizmo) {
        m_drag.gizmo = Rigid(box->center, m_localSpace ? RotationOf(w.GetWorldMatrix(roots.back())) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    }
    const float step = m_tool == Tool::Move ? MoveStep() : RotateStep();
    const float snap[3] = {step, step, step};
    const glm::mat4 before = m_drag.gizmo;
    const bool changed = ImGuizmo::Manipulate(glm::value_ptr(rect.view), glm::value_ptr(rect.proj), operation, ImGuizmo::LOCAL, glm::value_ptr(m_drag.gizmo), nullptr, step > 0.0f ? snap : nullptr);
    if (ImGuizmo::IsUsing() && m_drag.kind != DragKind::Gizmo) {
        const glm::mat4 now = m_drag.gizmo;
        BeginDrag(m_tool == Tool::Move ? "Move" : "Rotate", false);
        m_drag.kind = DragKind::Gizmo;
        m_drag.gizmoStart = before;
        m_drag.gizmo = now;
    }
    if (m_drag.kind != DragKind::Gizmo || !changed) return;

    glm::mat4 delta = m_drag.gizmo * glm::inverse(m_drag.gizmoStart);
    if (m_collisions && m_tool == Tool::Move) { // Along one axis after the other, up to whatever is in the way
        const glm::vec3 done = m_drag.now.center - m_drag.start.center, wanted = glm::vec3(m_drag.gizmo[3] - m_drag.gizmoStart[3]) - done;
        const std::vector<BuildObstacle> obstacles = CollectObstacles(w, m_drag.moving, GetMeshBounds());
        std::vector<OrientedBox> bodies = m_drag.bodies;
        for (OrientedBox& b : bodies) b.center += done;
        glm::vec3 moved(0.0f);
        for (int i = 0; i < 3; ++i) {
            const glm::vec3 axis(m_drag.gizmoStart[i]), part = axis * glm::dot(wanted, axis);
            const glm::vec3 allowed = part * MoveUntilBlocked(bodies, part, obstacles);
            for (OrientedBox& b : bodies) b.center += allowed;
            moved += allowed;
        }
        m_drag.now.center += moved;
        delta = glm::translate(glm::mat4(1.0f), done + moved);
    }
    MoveDragged(delta);
}

void StudioApp::DrawFaceHandles(const ViewRect& rect) {
    World& w = m_editWorld;
    const std::vector<entt::entity> roots = m_selection.Roots(w);
    const bool dragging = m_drag.kind == DragKind::Face;
    auto box = GetBoundingBox(w, roots, GetMeshBounds());
    if (!box || m_drag.kind == DragKind::Surface || m_drag.kind == DragKind::Marquee || AnyLockedByTeammate(roots)) return;
    // Effects, sounds and empty folders have no size
    const auto& reg = w.Registry();
    std::function<bool(entt::entity)> hasPart = [&](entt::entity e) {
        if (reg.all_of<PartComponent>(e)) return true;
        const auto children = w.GetChildren(e);
        return std::any_of(children.begin(), children.end(), hasPart);
    };
    if (std::none_of(roots.begin(), roots.end(), hasPart)) return;
    const bool single = roots.size() == 1 && reg.all_of<PartComponent>(roots.front());
    if (single) { box.emplace(); GetInstanceBox(w, roots.front(), GetMeshBounds(), *box); } // Without the parts inside it
    if (dragging) box = m_drag.now;

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(rect.min, rect.min + rect.size, true);
    const glm::mat4 viewProj = rect.proj * rect.view;
    const glm::vec3 toCamera = m_camera.position - box->center;
    constexpr ImU32 kColors[3] = {IM_COL32(236, 78, 78, 255), IM_COL32(110, 210, 80, 255), IM_COL32(70, 140, 250, 255)};
    struct Handle { ImVec2 at; float depth, along; int axis; float sign; };
    std::vector<Handle> handles;
    for (int i = 0; i < 6; ++i) {
        const int axis = i / 2;
        const float sign = i % 2 ? -1.0f : 1.0f;
        const glm::vec3 direction = box->Axes()[axis] * sign, face = box->center + direction * box->half[axis];
        const float away = 0.045f * std::max(glm::distance(m_camera.position, face), 1.0f); // The same distance on screen
        const auto a = ToScreen(viewProj, rect.min, rect.size, face), b = ToScreen(viewProj, rect.min, rect.size, face + direction * away);
        if (!a || !b) continue;
        draw->AddLine(*a, *b, (kColors[axis] & 0x00FFFFFF) | 0xA0000000, 2.0f);
        handles.push_back({*b, glm::dot(direction, toCamera), sign * (box->half[axis] + away), axis, sign});
    }
    std::sort(handles.begin(), handles.end(), [](const Handle& a, const Handle& b) { return a.depth < b.depth; }); // The nearest last
    const float scale = UiScale();
    const Handle* hovered = nullptr;
    if (m_drag.kind == DragKind::None && m_viewportHovered && !m_isFlying) {
        for (const Handle& h : handles) if (Length(ImGui::GetIO().MousePos - h.at) <= (kHandleRadius + 4.0f) * scale) hovered = &h;
    }
    for (const Handle& h : handles) {
        const bool active = &h == hovered || (dragging && h.axis == m_drag.axis && h.sign == m_drag.sign);
        const float radius = kHandleRadius * scale * (active ? 1.3f : 1.0f);
        draw->AddCircleFilled(h.at, radius, kColors[h.axis], 24);
        draw->AddCircle(h.at, radius, active ? IM_COL32_WHITE : IM_COL32(0, 0, 0, 140), 24, active ? 2.0f : 1.2f);
    }
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (dragging || (m_drag.kind == DragKind::None && hovered)) {
        const int axis = dragging ? m_drag.axis : hovered->axis;
        char text[64];
        if (dragging) {
            std::snprintf(text, sizeof(text), "%.2f", box->half[axis] * 2.0f);
            draw->AddText(ImGui::GetIO().MousePos + ImVec2(18.0f, 10.0f) + ImVec2(1, 1), IM_COL32(0, 0, 0, 200), text);
            draw->AddText(ImGui::GetIO().MousePos + ImVec2(18.0f, 10.0f), IM_COL32_WHITE, text);
        }
    }
    draw->PopClipRect();

    const Ray ray = RayAt(rect, ImGui::GetIO().MousePos);
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const auto along = ClosestOnAxis(ray, box->center, box->Axes()[hovered->axis]);
        if (!along) return;
        const Handle handle = *hovered;
        m_drag = {};
        BeginDrag("Scale", true);
        m_drag.kind = DragKind::Face;
        m_drag.single = single;
        m_drag.start = m_drag.now = *box;
        m_drag.axis = handle.axis;
        m_drag.sign = handle.sign;
        m_drag.along = *along;
    } else if (dragging && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        UpdateFaceDrag(ray);
    }
}

void StudioApp::DrawViewportHints(const ViewRect& rect) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float scale = UiScale();
    const float age = static_cast<float>(glfwGetTime() - m_pillTime);
    if (age < 1.6f && !m_pillText.empty()) {
        const float alpha = std::clamp((1.6f - age) / 0.35f, 0.0f, 1.0f) * std::clamp(age / 0.08f + 0.3f, 0.0f, 1.0f);
        const ImVec2 text = ImGui::CalcTextSize(m_pillText.c_str()), pad(16.0f * scale, 7.0f * scale);
        const ImVec2 at(rect.min.x + (rect.size.x - text.x) * 0.5f - pad.x, rect.min.y + 14.0f * scale), to = at + text + pad + pad;
        draw->AddRectFilled(at, to, IM_COL32(16, 18, 24, static_cast<int>(215 * alpha)), (to.y - at.y) * 0.5f);
        draw->AddRect(at, to, ImGui::GetColorU32(ImGuiCol_CheckMark, 0.7f * alpha), (to.y - at.y) * 0.5f);
        draw->AddText(at + pad, IM_COL32(255, 255, 255, static_cast<int>(255 * alpha)), m_pillText.c_str());
    }
    if (m_drag.kind == DragKind::Surface) {
        const std::string hint = m_keys.Text(Action::DragRotate) + " turn    " + m_keys.Text(Action::DragTilt) + " tilt    Alt no snap    Esc cancel";
        const ImVec2 text = ImGui::CalcTextSize(hint.c_str()), pad(12.0f * scale, 5.0f * scale);
        const ImVec2 at(rect.min.x + (rect.size.x - text.x) * 0.5f - pad.x, rect.min.y + rect.size.y - text.y - pad.y * 2.0f - 12.0f * scale), to = at + text + pad + pad;
        draw->AddRectFilled(at, to, IM_COL32(16, 18, 24, 190), 6.0f * scale);
        draw->AddText(at + pad, IM_COL32(225, 230, 240, 255), hint.c_str());
    }
}

// What the last frame cost, in a corner of the 3D view
void StudioApp::DrawPerformance(const ViewRect& rect) {
    const RenderStats& s = FrameStats();
    float sum = 0.0f, worst = 0.0f;
    for (const float ms : m_frameTimes) { sum += ms; worst = std::max(worst, ms); }
    const float average = std::max(sum / static_cast<float>(std::size(m_frameTimes)), 0.01f);
    const auto text = [](const char* format, auto... values) { char out[64]; std::snprintf(out, sizeof(out), format, values...); return std::string(out); };
    const std::string triangles = s.triangles >= 1000000 ? text("%.2f M", static_cast<double>(s.triangles) / 1e6) : s.triangles >= 10000 ? text("%.1f K", static_cast<double>(s.triangles) / 1e3) : text("%lld", s.triangles);
    const std::pair<const char*, std::string> rows[] = {
        {"FPS", text("%.0f", 1000.0f / average)}, {"Frame time", text("%.2f ms", average)}, {"Slowest", text("%.2f ms", worst)},
        {"CPU cull", text("%.2f ms", s.cullMs)}, {"Draw calls", text("%d", s.drawCalls)}, {"Instanced batches", text("%d", s.instancedBatches)},
        {"Visible / culled", text("%d / %d", s.visibleObjects, s.culledObjects)}, {"Triangles", triangles},
        {"Active lights", text("%d", s.activeLights)}, {"Active particles", text("%d", s.activeParticles)},
        {"Quality", text("%s, %d%%", GraphicsQualityToString(m_appliedGraphics.quality), static_cast<int>(std::lround(m_appliedGraphics.renderScale * 100.0f)))},
    };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float scale = UiScale(), line = ImGui::GetTextLineHeight() + 3.0f * scale, pad = 10.0f * scale, width = 236.0f * scale, graph = 34.0f * scale;
    const ImVec2 at(rect.min.x + pad, rect.min.y + pad), to(at.x + width, at.y + pad * 2.5f + line * static_cast<float>(std::size(rows)) + graph);
    draw->AddRectFilled(at, to, IM_COL32(12, 14, 20, 205), 8.0f * scale);
    float y = at.y + pad;
    for (const auto& [name, value] : rows) {
        draw->AddText(ImVec2(at.x + pad, y), IM_COL32(160, 170, 188, 255), name);
        draw->AddText(ImVec2(to.x - pad - ImGui::CalcTextSize(value.c_str()).x, y), IM_COL32(240, 244, 250, 255), value.c_str());
        y += line;
    }
    // One bar per frame. Full height is 33 ms, green keeps up with 60 FPS.
    const float bottom = to.y - pad, step = (width - pad * 2.0f) / static_cast<float>(std::size(m_frameTimes));
    for (int i = 0; i < static_cast<int>(std::size(m_frameTimes)); ++i) {
        const float ms = m_frameTimes[(m_frameTimeAt + i) % static_cast<int>(std::size(m_frameTimes))], x = at.x + pad + step * static_cast<float>(i);
        const ImU32 color = ms <= 17.5f ? IM_COL32(90, 210, 130, 255) : ms <= 34.0f ? IM_COL32(240, 190, 80, 255) : IM_COL32(240, 95, 90, 255);
        draw->AddRectFilled(ImVec2(x, bottom - graph * std::min(ms / 33.3f, 1.0f)), ImVec2(x + std::max(step - 0.5f, 1.0f), bottom), color);
    }
}

// -----------------------------------------------------------------------------
// The panel
// -----------------------------------------------------------------------------

// Settings changed by game scripts are previewed during Play Mode and undone on Stop.
void StudioApp::ApplyGraphicsSettings() {
    const GraphicsSettings settings = m_isPlaying ? m_playGraphics : GraphicsSettings{};
    m_renderer.SetGraphicsSettings(settings);
    m_vfx.SetMaxParticles(settings.maxParticles);
    if (settings.vsync != m_appliedGraphics.vsync) glfwSwapInterval(settings.vsync ? 1 : 0);
    if (settings.fullscreen && !m_appliedGraphics.fullscreen) {
        Logger::Info("Settings.Fullscreen only takes effect in the exported game.");
    }
    m_appliedGraphics = settings;
}

void StudioApp::DrawViewportPanel(float dt) {
    ApplyGraphicsSettings();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool open = ImGui::Begin("3D Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (!open) {
        EndStroke(true);
        if (m_drag.kind != DragKind::None) EndDrag(true);
        m_viewportHovered = m_isFlying = m_panning = false;
        m_camera.Update(dt);
        ImGui::End();
        return;
    }

    m_viewportHovered = ImGui::IsWindowHovered();
    const ImVec2 contentPos = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const int vpW = std::max(1, static_cast<int>(avail.x));
    const int vpH = std::max(1, static_cast<int>(avail.y));
    m_lastViewportMin  = contentPos;
    m_lastViewportSize = ImVec2(static_cast<float>(vpW), static_cast<float>(vpH));
    m_viewportFbo.Resize(vpW, vpH, m_appliedGraphics.renderScale);

    const ImGuiIO& io = ImGui::GetIO();
    const bool lockedCursor = m_isPlaying && (m_input.GetMouseBehavior() == MouseBehavior::LockCenter);
    UpdateCameraInput(lockedCursor);
    m_camera.Update(dt);

    // Forward viewport-relative pointer input to RmlUi during Play Mode
    m_lastUiConsumed = false;
    if (m_isPlaying && !lockedCursor && !m_isFlying) {
        const ImVec2 local = ImGui::GetMousePos() - contentPos;
        const bool inside = m_viewportHovered && local.x >= 0.0f && local.y >= 0.0f && local.x <= avail.x && local.y <= avail.y;
        m_lastUiConsumed = m_ui.ProcessPointer(local.x, local.y, ImGui::IsMouseDown(ImGuiMouseButton_Left), ImGui::IsMouseDown(ImGuiMouseButton_Right),
                                               inside ? io.MouseWheel : 0.0f, inside);
    }

    const float aspect = static_cast<float>(vpW) / static_cast<float>(vpH);
    const glm::mat4 view = m_camera.GetViewMatrix();
    const glm::mat4 proj = m_camera.GetProjectionMatrix(aspect);
    const float nowSec = static_cast<float>(glfwGetTime());
    World& world = ActiveWorld();
    const ViewRect rect{contentPos, m_lastViewportSize, view, proj};
    AimBrush(rect);

    // Everything selected, with what is inside it
    std::vector<entt::entity> highlighted;
    if (!m_isPlaying) {
        std::function<void(entt::entity)> add = [&](entt::entity e) {
            highlighted.push_back(e);
            for (const entt::entity child : world.GetChildren(e)) add(child);
        };
        for (const entt::entity root : m_selection.Roots(world)) add(root);
        std::sort(highlighted.begin(), highlighted.end());
    }

    // 1. Opaque Cel-Shader + Outlines + HDR Niagara VFX
    m_viewportFbo.Bind();
    m_viewportFbo.Clear(m_renderer.GetSkyColor(world));
    const glm::mat4 drawn = m_viewportFbo.NextProjection(proj, m_appliedGraphics);
    m_renderer.Render(world, view, drawn, m_camera.position, highlighted, true, nowSec);
    m_viewportFbo.CopyDepthForSoftParticles();
    m_vfx.Render(world, view, drawn, m_camera.position, m_viewportFbo.GetDepthCopyTexture(), m_viewportFbo.Width(), m_viewportFbo.Height(), nowSec, &m_anim);
    DrawBrushRing(drawn * view);
    if (m_showColliders) {
        m_physics.GatherDebugBoxes(world, m_debugBoxes);
        m_renderer.RenderDebugColliders(m_debugBoxes, view, drawn);
    }
    m_viewportFbo.Unbind();

    // 2. Dual-Kawase HDR Bloom + Tone-Mapping -> Display Texture (RGBA8)
    m_viewportFbo.UseSky(m_renderer.SkyCube());
    m_viewportFbo.ResolvePostProcess(m_renderer.UsedLighting(), m_appliedGraphics, drawn*view, nowSec, false);

    // 3. RmlUi Game HUD Overlay (AFTER Bloom/Tonemapping, BEFORE Dear ImGui!)
    m_ui.Update(world, vpW, vpH);
    m_viewportFbo.BindDisplayTarget();
    m_ui.Render(vpW, vpH);
    m_viewportFbo.Unbind();

    ImGui::Image((ImTextureID)(uintptr_t)m_viewportFbo.GetColorTexture(), avail, ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));

    // Building only in Edit Mode, so clicks on the game's UI and combat never conflict with it
    if (!m_isPlaying) {
        DrawTeammates(proj * view, contentPos, avail);
        UpdateBuildTools(rect, dt);
    }
    DrawViewportHints(rect);
    m_frameTimes[m_frameTimeAt] = io.DeltaTime * 1000.0f;
    m_frameTimeAt = (m_frameTimeAt + 1) % static_cast<int>(std::size(m_frameTimes));
    if (m_showPerformance) DrawPerformance(rect);

    if (std::exchange(m_viewMenu, false)) {
        const entt::entity e = PickEntity(rect);
        const auto* part = e != entt::null ? world.Registry().try_get<PartComponent>(e) : nullptr;
        if (e != entt::null && !(part && part->locked) && !world.Registry().all_of<TerrainComponent>(e) && !m_selection.Contains(world.GetUuid(e))) Select(e);
        ImGui::OpenPopup("ViewMenu");
    }
    if (ImGui::BeginPopup("ViewMenu")) {
        DrawInstanceMenu(m_selection.IsEmpty() ? world.GetWorkspace() : Selected());
        ImGui::EndPopup();
    }
    ImGui::End();
}

} // namespace velvet
