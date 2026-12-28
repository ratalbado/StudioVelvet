// StudioApp: the Explorer panel.

#include "editor/StudioApp.hpp"

#include <algorithm>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "engine/core/Log.hpp"

namespace velvet {

namespace {
constexpr const char* kDragDropEntityPayload = "VELVET_ENTITY_ID";
constexpr const char* kDragDropAssetPayload  = "VELVET_ASSET_PATH";
}

void StudioApp::CollectExplorerRows(entt::entity entity, int depth, std::vector<ExplorerRow>& rows) {
    World& w = ActiveWorld();
    const uint64_t uuid = w.GetUuid(entity);
    const auto children = w.GetChildren(entity);
    bool open;
    if (!m_explorerFilter.empty()) {
        if (!m_explorerMatches.contains(uuid)) return;
        open = true;
    } else {
        const auto it = m_explorerOpen.find(uuid);
        open = it != m_explorerOpen.end() ? it->second : entity == w.GetDataModel() || entity == w.GetWorkspace() || entity == w.GetStarterGui();
    }
    rows.push_back({entity, depth, !children.empty(), open});
    if (open) for (const entt::entity child : children) CollectExplorerRows(child, depth + 1, rows);
}

void StudioApp::DrawExplorerPanel() {
    if (!BeginPanel("Explorer")) { ImGui::End(); return; }
    World& w = ActiveWorld();
    const float s = UiScale();

    SearchField("Explorer", "Search", m_explorerFilter, ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 6.0f * s);
    ImGui::SameLine(0.0f, 6.0f * s);
    if (IconButton("Add", Icon::Plus, "Insert into the selected Instance")) { m_classFilter.clear(); ImGui::OpenPopup("AddMenu"); }
    if (ImGui::BeginPopup("AddMenu")) { DrawClassPicker(entt::null); ImGui::EndPopup(); }

    if (!m_explorerFilter.empty()) { // What matches by name or class, and everything it is in
        m_explorerMatches.clear();
        const auto view = w.Registry().view<InstanceComponent>();
        for (const entt::entity e : view) {
            const auto& inst = view.get<InstanceComponent>(e);
            if (!ContainsText(inst.name, m_explorerFilter) && !ContainsText(ClassTypeToString(inst.classType), m_explorerFilter)) continue;
            for (entt::entity p = e; p != entt::null && m_explorerMatches.insert(w.GetUuid(p)).second; p = w.Registry().get<HierarchyComponent>(p).parent) {}
        }
    }

    // Selected somewhere else, e.g. in the 3D view: open what it is in and scroll there
    int scrollTo = -1;
    const entt::entity primary = Selected();
    const bool reveal = m_explorerSeen != m_selection.Version() && primary != entt::null;
    if (reveal) for (entt::entity p = w.Registry().get<HierarchyComponent>(primary).parent; p != entt::null; p = w.Registry().get<HierarchyComponent>(p).parent) m_explorerOpen[w.GetUuid(p)] = true;
    m_explorerSeen = m_selection.Version();

    std::vector<ExplorerRow> rows;
    CollectExplorerRows(w.GetDataModel(), 0, rows);
    if (reveal) for (size_t i = 0; i < rows.size(); ++i) if (rows[i].entity == primary) scrollTo = static_cast<int>(i);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    if (ImGui::BeginChild("ExplorerTree")) {
        const float height = ImGui::GetFontSize() + 8.0f * s;
        if (scrollTo >= 0) {
            const float top = height * static_cast<float>(scrollTo), view = ImGui::GetWindowHeight();
            if (top < ImGui::GetScrollY()) ImGui::SetScrollY(std::max(top - height * 2.0f, 0.0f));
            else if (top + height > ImGui::GetScrollY() + view) ImGui::SetScrollY(top + height * 3.0f - view);
        }
        ImGuiListClipper clipper; // Only visible rows are drawn, so big maps stay fast
        clipper.Begin(static_cast<int>(rows.size()), height);
        if (scrollTo >= 0) clipper.IncludeItemByIndex(scrollTo); // The rename field needs to exist
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                if (w.IsValid(rows[static_cast<size_t>(i)].entity)) DrawExplorerRow(rows[static_cast<size_t>(i)], i, rows);
                else ImGui::Dummy(ImVec2(1.0f, height)); // Deleted by the menu of a row above
            }
        }
        // Empty space below: nothing selected
        if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_selection.Clear();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::End();
}

void StudioApp::DrawExplorerRow(const ExplorerRow& row, int index, const std::vector<ExplorerRow>& rows) {
    World& w = ActiveWorld();
    const auto& inst = w.Registry().get<InstanceComponent>(row.entity);
    const uint64_t uuid = w.GetUuid(row.entity);
    const ImGuiIO& io = ImGui::GetIO();
    const float s = UiScale(), height = ImGui::GetFontSize() + 8.0f * s, font = ImGui::GetFontSize();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = std::max(ImGui::GetContentRegionAvail().x, 10.0f);
    const bool selected = m_selection.Contains(uuid), isProtected = w.IsProtectedService(row.entity);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImGuiStyle& style = ImGui::GetStyle();

    ImGui::PushID(reinterpret_cast<const void*>(static_cast<uintptr_t>(uuid)));
    if (index % 2 == 1) draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), ImGui::GetColorU32(ImGuiCol_TableRowBgAlt));

    const float x = at.x + 4.0f * s + static_cast<float>(row.depth) * 14.0f * s, middle = at.y + height * 0.5f;
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##Row", ImVec2(width, height), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup | ImGuiHoveredFlags_AllowWhenOverlappedByItem);
    const bool onArrow = row.hasChildren && io.MousePos.x < x + 14.0f * s;
    if (selected) draw->AddRectFilled(ImVec2(at.x + 2.0f * s, at.y), ImVec2(at.x + width - 2.0f * s, at.y + height), ImGui::GetColorU32(ImGuiCol_HeaderActive), style.FrameRounding);
    else if (hovered) draw->AddRectFilled(ImVec2(at.x + 2.0f * s, at.y), ImVec2(at.x + width - 2.0f * s, at.y + height), ImGui::GetColorU32(ImGuiCol_HeaderHovered, 0.7f), style.FrameRounding);

    // Mouse
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (onArrow) {
            m_explorerOpen[uuid] = !row.open;
        } else if (io.KeyShift && m_explorerAnchor != 0) { // From the last clicked one to here
            int from = -1;
            for (size_t i = 0; i < rows.size(); ++i) if (w.IsValid(rows[i].entity) && w.GetUuid(rows[i].entity) == m_explorerAnchor) from = static_cast<int>(i);
            std::vector<uint64_t> range = io.KeyCtrl ? m_selection.Uuids() : std::vector<uint64_t>();
            if (from < 0) from = index;
            for (int i = from; ; i += from < index ? 1 : -1) {
                range.push_back(w.GetUuid(rows[static_cast<size_t>(i)].entity));
                if (i == index) break;
            }
            m_selection.Set(range);
        } else if (io.KeyCtrl) {
            m_selection.Toggle(uuid);
            m_explorerAnchor = uuid;
        } else if (!selected) {
            Select(row.entity);
            m_explorerAnchor = uuid;
        }
        m_explorerSeen = m_selection.Version();
    }
    // A click on one of several selected ones: only that one, but not if they are being dragged
    if (selected && m_selection.Count() > 1 && ImGui::IsItemDeactivated() && hovered && !onArrow && !io.KeyCtrl && !io.KeyShift && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ImGui::GetDragDropPayload()) {
        Select(row.entity);
        m_explorerAnchor = uuid;
        m_explorerSeen = m_selection.Version();
    }
    if (hovered && !onArrow && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (inst.classType == ClassType::Script || inst.classType == ClassType::ModuleScript) { m_activeScript = row.entity; m_activeFile = -1; m_focusScriptEditor = true; }
        else if (row.hasChildren) m_explorerOpen[uuid] = !row.open;
        else if (w.Registry().all_of<PartComponent>(row.entity)) FocusSelected();
    }

    // Drag to another parent
    if (!isProtected && !onArrow && ImGui::BeginDragDropSource()) {
        const uint32_t raw = static_cast<uint32_t>(row.entity);
        if (!m_selection.Contains(uuid)) Select(row.entity);
        ImGui::SetDragDropPayload(kDragDropEntityPayload, &raw, sizeof(raw));
        const size_t count = m_selection.Roots(w).size();
        if (count > 1) ImGui::Text("Move %zu Instances", count); else ImGui::Text("Move %s", inst.name.c_str());
        ImGui::EndDragDropSource();
    }
    if (row.entity != w.GetDataModel() && row.entity != w.GetLighting() && ImGui::BeginDragDropTarget()) {
        if (ImGui::AcceptDragDropPayload(kDragDropEntityPayload)) ReparentSelected(row.entity);
        if (const ImGuiPayload* assetPayload = ImGui::AcceptDragDropPayload(kDragDropAssetPayload)) {
            const std::string droppedPath(static_cast<const char*>(assetPayload->Data));
            if (!ApplyAssetToEntity(row.entity, droppedPath)) {
                Select(row.entity);
                InsertAsset(droppedPath);
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (ImGui::BeginPopupContextItem("Menu")) {
        if (ImGui::IsWindowAppearing() && !m_selection.Contains(uuid)) { Select(row.entity); m_explorerSeen = m_selection.Version(); }
        ImGui::PopStyleVar(2); // Those of the tree
        DrawInstanceMenu(row.entity);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        ImGui::EndPopup();
    }
    if (!w.IsValid(row.entity)) { ImGui::PopID(); return; } // The menu deleted it

    // Contents
    if (row.hasChildren) ImGui::RenderArrow(draw, ImVec2(x - 1.0f * s, middle - font * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled), row.open ? ImGuiDir_Down : ImGuiDir_Right, 0.8f);
    DrawIcon(draw, IconFor(inst.classType), ImVec2(x + 22.0f * s, middle), 15.0f * s, ImGui::GetColorU32(IconColor(inst.classType, m_themes.Current().IsLight())));
    const float textX = x + 34.0f * s;
    const ImVec2 next = ImGui::GetCursorScreenPos();

    if (m_renaming == uuid) {
        ImGui::SetCursorScreenPos(ImVec2(textX - 4.0f * s, at.y));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f * s, 3.0f * s));
        ImGui::SetNextItemWidth(std::max(at.x + width - textX - 6.0f * s, 60.0f * s));
        const bool starting = std::exchange(m_renameFocus, false);
        if (starting) { m_renameText = inst.name; ImGui::SetKeyboardFocusHere(); }
        const bool enter = ImGui::InputText("##Rename", &m_renameText, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopStyleVar();
        if (isProtected) m_renaming = 0;
        else if (enter || (ImGui::IsItemDeactivated() && !ImGui::IsKeyPressed(ImGuiKey_Escape, false))) { m_renaming = 0; RenameEntity(row.entity, m_renameText); }
        else if (ImGui::IsItemDeactivated()) m_renaming = 0;
    } else {
        std::string label = inst.name;
        float right = at.x + width - 6.0f * s;
        const bool canInsert = hovered && row.entity != w.GetLighting() && row.entity != w.GetDataModel() && !ImGui::GetDragDropPayload();
        const bool popupOpen = ImGui::IsPopupOpen("QuickInsert");
        if (canInsert || popupOpen) { // The "+" button
            const float size = height - 4.0f * s;
            right -= size;
            const ImVec2 plus(right, at.y + 2.0f * s);
            ImGui::SetCursorScreenPos(plus);
            if (ImGui::InvisibleButton("##Plus", ImVec2(size, size))) { m_classFilter.clear(); ImGui::OpenPopup("QuickInsert"); }
            const bool over = ImGui::IsItemHovered();
            draw->AddCircleFilled(ImVec2(plus.x + size * 0.5f, plus.y + size * 0.5f), size * 0.48f, ImGui::GetColorU32(ImGuiCol_CheckMark, over ? 1.0f : 0.75f), 20);
            DrawIcon(draw, Icon::Plus, ImVec2(plus.x + size * 0.5f, plus.y + size * 0.5f), size * 0.75f, IM_COL32_WHITE);
            if (over) ImGui::SetTooltip("Insert into %s", inst.name.c_str());
        }
        if (const CollabUser* user = LockedByTeammate(row.entity)) {
            const ImVec4 color(user->color.r, user->color.g, user->color.b, 1.0f);
            const float w1 = ImGui::CalcTextSize(user->name.c_str()).x;
            right -= w1 + 6.0f * s;
            draw->AddText(ImVec2(right, middle - font * 0.5f), ImGui::GetColorU32(color), user->name.c_str());
        }
        const auto* part = w.Registry().try_get<PartComponent>(row.entity);
        if (part && part->locked) { right -= font; DrawIcon(draw, Icon::Lock, ImVec2(right + font * 0.4f, middle), font * 0.85f, ImGui::GetColorU32(ImGuiCol_TextDisabled)); }
        ImGui::RenderTextEllipsis(draw, ImVec2(textX, middle - font * 0.5f), ImVec2(std::max(right - 4.0f * s, textX), at.y + height), std::max(right - 4.0f * s, textX), label.c_str(), nullptr, nullptr);
        if (ImGui::IsPopupOpen("QuickInsert")) {
            ImGui::PopStyleVar(2);
            if (ImGui::BeginPopup("QuickInsert")) { DrawClassPicker(row.entity); ImGui::EndPopup(); }
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        }
    }
    ImGui::SetCursorScreenPos(next);
    ImGui::PopID();
}

// Right-click in the Explorer or the 3D view
void StudioApp::DrawInstanceMenu(entt::entity entity) {
    World& w = ActiveWorld();
    if (!w.IsValid(entity)) return;
    const bool isProtected = w.IsProtectedService(entity);
    auto item = [&](Action action, const char* label = nullptr) {
        if (ImGui::MenuItem(label ? label : Keybinds::Info(action).label, m_keys.Text(action).c_str(), false, CanRun(action))) RunAction(action);
    };
    if (entity == w.GetSoundService() && HasFileDialogs()) {
        if (ImGui::MenuItem("Import SFX...")) ImportSfxIntoSoundService(PickAudioFilesToImport());
        ImGui::Separator();
    }
    if (entity != w.GetDataModel() && entity != w.GetLighting()) {
        if (ImGui::BeginMenu("Insert Object...")) { DrawInsertMenuItems(entity); ImGui::EndMenu(); }
        ImGui::Separator();
    }
    if (!isProtected) {
        for (const Action a : {Action::Cut, Action::Copy}) item(a);
    }
    item(Action::Paste);
    if (entity != w.GetDataModel() && entity != w.GetLighting()) item(Action::PasteInto, "Paste Into");
    if (isProtected) return;
    item(Action::Duplicate);
    item(Action::Delete);
    ImGui::Separator();
    item(Action::Group);
    if (w.Registry().get<InstanceComponent>(entity).classType == ClassType::Folder) item(Action::Ungroup);
    item(Action::Rename);
    if (w.Registry().any_of<PartComponent, VfxSystemComponent, SoundComponent, HierarchyComponent>(entity)) item(Action::FocusSelection, "Zoom To");
    if (auto* part = w.Registry().try_get<PartComponent>(entity); part && !LockedByTeammate(entity)) {
        if (ImGui::MenuItem(part->locked ? "Unlock" : "Lock")) {
            const bool lock = !part->locked;
            RecordEdit(lock ? "Lock" : "Unlock", [&] {
                for (const entt::entity e : m_selection.Entities(w)) {
                    auto* p = w.Registry().try_get<PartComponent>(e);
                    if (!p || LockedByTeammate(e)) continue;
                    m_undo.Track(w, w.GetUuid(e));
                    p->locked = lock;
                }
            });
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Locked parts cannot be clicked or dragged in the 3D view");
    }
    if (w.Registry().all_of<ScriptComponent>(entity) && ImGui::MenuItem("Open in Script Editor")) { m_activeScript = entity; m_activeFile = -1; m_focusScriptEditor = true; }
}

} // namespace velvet
