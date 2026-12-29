// StudioApp: the menu bar, the ribbon below it, inserting things, and the command palette.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cstdio>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/project/AiContext.hpp"

namespace velvet {

namespace {

struct InsertableClass { ClassType type; const char* name; const char* what; };
constexpr InsertableClass kClasses[] = {
    {ClassType::Part, "Part", "A block"},
    {ClassType::MeshPart, "MeshPart", "A 3D model (.glb), with animations"},
    {ClassType::PointLight, "PointLight", "Light in all directions"},
    {ClassType::AreaLight, "AreaLight", "Rectangular emitter along local -Z"},
    {ClassType::EmissiveLight, "EmissiveLight", "Soft spherical emitter"},
    {ClassType::SpotLight, "SpotLight", "A cone along local -Z"},
    {ClassType::Script, "Script", "Luau code"},
    {ClassType::ModuleScript, "ModuleScript", "Reusable Luau module loaded via require()"},
    {ClassType::Folder, "Folder", "Keeps things together"},
    {ClassType::Terrain, "Terrain", "Ground to sculpt and paint, with a lake"},
    {ClassType::VfxSystem, "VfxSystem", "Particles and effects"},
    {ClassType::Sound, "Sound", "Music or a 3D sound"},
    {ClassType::ScreenGui, "ScreenGui", "Buttons, bars and text on the screen"},
};

constexpr const char* kTabs[] = {"Home", "Model", "Terrain", "View", "Test", "Collaborate", "Theme"};
enum Tab { kHome, kModel, kTerrain, kView, kTest, kCollaborate, kTheme };

ImU32 Color(ImVec4 c) { return ImGui::GetColorU32(IconColorOnTheme(c)); }
const ImVec4 kGreen(0.30f, 0.82f, 0.45f, 1.0f), kRed(0.95f, 0.38f, 0.38f, 1.0f), kGold(1.0f, 0.80f, 0.32f, 1.0f);

} // namespace

void BeginCard() {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->ChannelsSplit(2);
    draw->ChannelsSetCurrent(1);
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f * UiScale(), 2.0f * UiScale()));
}

void EndCard(const char* caption) {
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    const float s = UiScale();
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    const ImVec2 cardLow(low.x - 5.0f * s, low.y - 4.0f * s), cardHigh(high.x + 5.0f * s, low.y + 56.0f * s + ImGui::GetFontSize() + 4.0f * s);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->ChannelsSetCurrent(0);
    const float rounding = ImGui::GetStyle().FrameRounding + 2.0f * s;
    draw->AddRectFilled(cardLow, cardHigh, ImGui::GetColorU32(ImGuiCol_Header, 0.45f), rounding);
    draw->AddRect(cardLow, cardHigh, ImGui::GetColorU32(ImGuiCol_Border, 0.7f), rounding);
    const float size = ImGui::GetFontSize() * 0.82f;
    const ImVec2 text = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, caption);
    draw->AddText(ImGui::GetFont(), size, ImVec2((cardLow.x + cardHigh.x - text.x) * 0.5f, cardHigh.y - text.y - 2.0f * s), ImGui::GetColorU32(ImGuiCol_TextDisabled), caption);
    draw->ChannelsMerge();
    ImGui::SameLine(0.0f, 16.0f * s);
}

namespace {

// "Move snap": Off, 0.1, ...
template <size_t N>
bool SnapCombo(const char* id, const char* label, const float (&steps)[N], float& value, const char* unit) {
    char preview[48];
    if (value > 0.0f) std::snprintf(preview, sizeof(preview), "%s %g%s", label, value, unit);
    else std::snprintf(preview, sizeof(preview), "%s Off", label);
    bool changed = false;
    ImGui::SetNextItemWidth(116.0f * UiScale());
    if (ImGui::BeginCombo(id, preview)) {
        for (const float step : steps) {
            char text[24];
            if (step > 0.0f) std::snprintf(text, sizeof(text), "%g%s", step, unit); else std::snprintf(text, sizeof(text), "Off");
            if (ImGui::Selectable(text, step == value)) { value = step; changed = true; }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Hold Alt while dragging to skip snapping");
    return changed;
}

} // namespace

// -----------------------------------------------------------------------------
// Menu bar
// -----------------------------------------------------------------------------

void StudioApp::DrawInsertMenuItems(entt::entity parent) {
    World& w = ActiveWorld();
    const bool light = m_themes.Current().IsLight();
    for (const InsertableClass& c : kClasses) {
        if (parent != entt::null && ((parent == w.GetStarterGui()) != (c.type == ClassType::ScreenGui) || (parent == w.GetSoundService() && c.type != ClassType::Sound))) continue;
        IconText(IconFor(c.type), ImGui::GetColorU32(IconColor(c.type, light)));
        if (ImGui::MenuItem(c.name)) InsertEntity(c.type, parent != entt::null ? parent : Selected());
    }
}

void StudioApp::DrawMainMenu() {
    if (!ImGui::BeginMainMenuBar()) return;
    auto item = [&](Action action) {
        if (ImGui::MenuItem(Keybinds::Info(action).label, m_keys.Text(action).c_str(), false, CanRun(action))) RunAction(action);
    };
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Reset Default Scene", nullptr, false, !m_isPlaying && !IsGuest())) {
            RunGuarded([this] {
                ClearEditRuntime();
                ClearUndo();
                WriteStarterAudioFiles(m_project.Root()); // The demo scene uses these
                WriteStarterHudFiles(m_project.Root());
                m_editWorld.PopulateDefaultScene();
                m_editWorld.Registry().get<LightingComponent>(m_editWorld.GetLighting()) = BuiltinLighting(0);
                m_scenePath.clear(); // So Ctrl+S cannot overwrite the scene that was open
                MarkSceneSaved();
                m_anim.Update(m_editWorld, 0.0f);
                Select(m_editWorld.FindFirstChild(m_editWorld.GetStarterGui(), "MainHud"));
                m_activeScript = m_editWorld.FindFirstChild(m_editWorld.GetWorkspace(), "HudCombatScript");
                Logger::Info("Default scene reset.");
                m_collab.SceneReplaced("");
            });
        }
        DrawFileMenuSceneItems();
        ImGui::Separator();
        item(Action::Settings);
        if (ImGui::MenuItem("Switch Project / Project Hub")) ShowHub();
        if (ImGui::MenuItem("Exit")) glfwSetWindowShouldClose(m_window, GLFW_TRUE);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        const std::string undo = "Undo " + m_undo.UndoName(), redo = "Redo " + m_undo.RedoName();
        if (ImGui::MenuItem(undo.c_str(), m_keys.Text(Action::Undo).c_str(), false, CanRun(Action::Undo))) RunAction(Action::Undo);
        if (ImGui::MenuItem(redo.c_str(), m_keys.Text(Action::Redo).c_str(), false, CanRun(Action::Redo))) RunAction(Action::Redo);
        ImGui::Separator();
        for (const Action a : {Action::Cut, Action::Copy, Action::Paste, Action::PasteInto, Action::Duplicate, Action::Delete}) item(a);
        ImGui::Separator();
        for (const Action a : {Action::SelectAll, Action::Group, Action::Ungroup, Action::Rename, Action::FocusSelection}) item(a);
        ImGui::Separator();
        for (const Action a : {Action::RotateSelection, Action::TiltSelection}) item(a);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Insert")) { DrawInsertMenuItems(entt::null); ImGui::EndMenu(); }
    DrawCollabMenu();
    if (ImGui::BeginMenu("Layout")) {
        if (ImGui::MenuItem("Reset Studio Dock Layout")) m_dockLayoutBuilt = false;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::MenuItem("Copy AI Prompt")) {
            ImGui::SetClipboardText(kAiContextMarkdown);
            ShowPill("AI Prompt copied to clipboard!");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copies AI_CONTEXT.md so any AI chat can write Roblox Luau for StudioVelvet");
        ImGui::Separator();
        if (ImGui::BeginMenu("About StudioVelvet")) {
            ImGui::TextUnformatted("StudioVelvet " VELVET_ENGINE_VERSION);
            ImGui::TextDisabled("Make a game, script it in Luau, export it as one program.");
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }

    char status[96];
    std::snprintf(status, sizeof(status), "%s   %.0f FPS", m_collab.IsLive() ? ("Team: " + std::to_string(m_collab.Users().size())).c_str() : "", m_smoothedFps);
    const char* mode = m_isPlaying ? "PLAYING" : "EDITING";
    const float pad = 10.0f * UiScale(), width = ImGui::CalcTextSize(status).x + ImGui::CalcTextSize(mode).x + pad * 3.0f;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width - pad));
    ImGui::TextDisabled("%s", status);
    ImGui::SameLine(0.0f, pad);
    const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::CalcTextSize(mode);
    const ImVec4 color = IconColorOnTheme(m_isPlaying ? kGreen : ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(at.x, at.y + 2.0f), ImVec2(at.x + size.x + pad, at.y + ImGui::GetFrameHeight() - 2.0f), ImGui::GetColorU32(WithAlpha(color, 0.22f)), 20.0f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad * 0.5f);
    ImGui::TextColored(color, "%s", mode);
    ImGui::EndMainMenuBar();
}

// -----------------------------------------------------------------------------
// Ribbon
// -----------------------------------------------------------------------------

void StudioApp::DrawRibbon() {
    const float s = UiScale(), cards = 56.0f * s + ImGui::GetFontSize() + 16.0f * s;
    const float height = ImGui::GetFrameHeight() + cards + 6.0f * s;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * s, 2.0f * s));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool open = ImGui::BeginViewportSideBar("##Ribbon", ImGui::GetMainViewport(), ImGuiDir_Up, height,
                                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
    if (!open) { ImGui::End(); return; }

    // Tabs
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
    for (int i = 0; i < static_cast<int>(std::size(kTabs)); ++i) {
        if (i == kTheme && !kShowThemeMenus) continue;
        const ImVec2 at = ImGui::GetCursorScreenPos(), size(ImGui::CalcTextSize(kTabs[i]).x + 22.0f * s, ImGui::GetFrameHeight());
        if (ImGui::InvisibleButton(kTabs[i], size)) {
            m_ribbonTab = i;
            if (i != kTerrain) SetTerrainTool(TerrainTool::None);
        }
        const float hover = Animate(ImGui::GetItemID(), ImGui::IsItemHovered()), on = Animate(ImGui::GetItemID() + 1, m_ribbonTab == i);
        draw->AddText(ImVec2(at.x + 11.0f * s, at.y + (size.y - ImGui::GetFontSize()) * 0.5f),
                      ImGui::GetColorU32(Mix(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), ImGui::GetStyleColorVec4(ImGuiCol_Text), std::max(hover * 0.7f, on))), kTabs[i]);
        const float half = (size.x * 0.5f - 11.0f * s) * on;
        if (on > 0.02f) draw->AddRectFilled(ImVec2(at.x + size.x * 0.5f - half, at.y + size.y - 2.5f * s), ImVec2(at.x + size.x * 0.5f + half, at.y + size.y), ImGui::GetColorU32(WithAlpha(accent, on)), 2.0f);
        ImGui::SameLine(0.0f, 2.0f * s);
    }
    ImGui::NewLine();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("Cards", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.0f) ImGui::SetScrollX(ImGui::GetScrollX() - ImGui::GetIO().MouseWheel * 60.0f * s); // A narrow window
    ImGui::SetCursorPos(ImVec2(6.0f * s, 6.0f * s));

    const bool light = m_themes.Current().IsLight();
    auto tip = [&](Action action) { // Good until the next call
        static std::string text;
        const std::string keys = m_keys.Text(action);
        text = std::string(Keybinds::Info(action).label) + (keys.empty() ? "" : "  (" + keys + ")");
        return text.c_str();
    };
    auto big = [&](const char* label, Icon icon, Action action, bool active = false, ImU32 color = 0) {
        if (RibbonButton(label, icon, tip(action), active, color, CanRun(action))) RunAction(action);
        ImGui::SameLine();
    };
    auto two = [&](const char* a, Icon iconA, Action actionA, const char* b, Icon iconB, Action actionB) {
        const float width = std::max(ImGui::CalcTextSize(a).x, ImGui::CalcTextSize(b).x) + 36.0f * s;
        ImGui::BeginGroup();
        if (RibbonRow(a, iconA, tip(actionA), width, false, CanRun(actionA))) RunAction(actionA);
        if (RibbonRow(b, iconB, tip(actionB), width, false, CanRun(actionB))) RunAction(actionB);
        ImGui::EndGroup();
        ImGui::SameLine();
    };

    auto toolsCard = [&] {
        BeginCard();
        big("Select", Icon::Select, Action::ToolSelect, m_tool == Tool::Select);
        big("Move", Icon::Move, Action::ToolMove, m_tool == Tool::Move);
        big("Scale", Icon::Scale, Action::ToolScale, m_tool == Tool::Scale);
        big("Rotate", Icon::Rotate, Action::ToolRotate, m_tool == Tool::Rotate);
        EndCard("Tools");
    };
    auto snapCard = [&] {
        static constexpr float kMove[] = {0.0f, 0.1f, 0.25f, 0.5f, 1.0f, 2.0f}, kRotate[] = {0.0f, 5.0f, 15.0f, 45.0f, 90.0f};
        BeginCard();
        ImGui::BeginGroup();
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f * s, (27.0f * s - ImGui::GetFontSize()) * 0.5f));
        m_settingsChanged |= SnapCombo("##MoveSnap", "Move", kMove, m_moveSnap, "");
        m_settingsChanged |= SnapCombo("##RotateSnap", "Turn", kRotate, m_rotateSnap, "\xC2\xB0");
        ImGui::PopStyleVar();
        ImGui::EndGroup();
        ImGui::SameLine();
        if (RibbonButton(m_localSpace ? "Local" : "World", m_localSpace ? Icon::Local : Icon::World, tip(Action::ToggleSpace), m_localSpace)) RunAction(Action::ToggleSpace);
        ImGui::SameLine();
        if (RibbonButton("Collisions", Icon::Collisions, m_collisions ? "On: parts stop at each other" : "Off: parts can overlap", m_collisions)) RunAction(Action::ToggleCollisions);
        EndCard("Snap");
    };
    auto insertCard = [&](bool all) {
        BeginCard();
        for (const InsertableClass& c : kClasses) {
            if (!all && c.type != ClassType::Part && c.type != ClassType::MeshPart && c.type != ClassType::Script) continue;
            if (RibbonButton(c.name, IconFor(c.type), c.what, false, ImGui::GetColorU32(IconColor(c.type, light)))) InsertEntity(c.type, Selected());
            ImGui::SameLine();
        }
        if (!all) {
            if (RibbonButton("Effects", Icon::Vfx, "Fire, magic, water and more, ready to use", m_vfxStudio.IsOpen(), ImGui::GetColorU32(IconColor(ClassType::VfxSystem, light)))) { if (m_vfxStudio.IsOpen()) m_vfxStudio.Close(); else m_vfxStudio.Open(0); }
            ImGui::SameLine();
            if (RibbonButton("More", Icon::Plus, "Insert something else")) { m_classFilter.clear(); ImGui::OpenPopup("InsertMore"); }
            if (ImGui::BeginPopup("InsertMore")) { DrawClassPicker(entt::null); ImGui::EndPopup(); }
        }
        EndCard("Insert");
    };
    auto playCard = [&] {
        BeginCard();
        if (!m_isPlaying) big("Play", Icon::Play, Action::Play, false, Color(kGreen));
        else big("Stop", Icon::Stop, Action::Stop, true, Color(kRed));
        EndCard("Test");
    };

    switch (m_ribbonTab) {
        case kHome:
            playCard();
            toolsCard();
            snapCard();
            insertCard(false);
            BeginCard();
            two("Undo", Icon::Undo, Action::Undo, "Redo", Icon::Redo, Action::Redo);
            two("Copy", Icon::Copy, Action::Copy, "Paste", Icon::Paste, Action::Paste);
            two("Duplicate", Icon::Duplicate, Action::Duplicate, "Delete", Icon::Delete, Action::Delete);
            EndCard("Edit");
            break;
        case kModel:
            toolsCard();
            snapCard();
            insertCard(true);
            BeginCard();
            two("Group", Icon::Group, Action::Group, "Ungroup", Icon::Ungroup, Action::Ungroup);
            two("Turn 90\xC2\xB0", Icon::Turn, Action::RotateSelection, "Tilt 90\xC2\xB0", Icon::Tilt, Action::TiltSelection);
            EndCard("Arrange");
            break;
        case kTerrain: DrawTerrainTab(); break;
        case kView:
            BeginCard();
            if (RibbonButton("Lighting", Icon::Palette, "Lighting Studio", m_showLighting)) m_showLighting = !m_showLighting;
            ImGui::SameLine();
            DrawGrassButton();
            ImGui::SameLine();
            if (RibbonButton("VFX Studio", Icon::Vfx, "Edit particles and effects", m_vfxStudio.IsOpen())) { if (m_vfxStudio.IsOpen()) m_vfxStudio.Close(); else m_vfxStudio.Open(0); }
            ImGui::SameLine();
            big("Zoom to", Icon::Focus, Action::FocusSelection);
            if (RibbonButton("Colliders", Icon::Colliders, "Show the physics shapes", m_showColliders)) m_showColliders = !m_showColliders;
            ImGui::SameLine();
            if (RibbonButton("Performance", Icon::Focus, tip(Action::Performance), m_showPerformance)) RunAction(Action::Performance);
            EndCard("3D view");
            BeginCard();
            if (RibbonButton("Reset Layout", Icon::Layout, "Put all panels back where they belong")) m_dockLayoutBuilt = false;
            ImGui::SameLine();
            for (const auto& [name, icon] : {std::pair<const char*, Icon>{"Script Editor", Icon::Code}, {"Asset Browser", Icon::Folder}, {"Output", Icon::Keyboard}, {"Team Create", Icon::People}}) {
                if (RibbonButton(name, icon, "Show this panel")) ImGui::SetWindowFocus(name);
                ImGui::SameLine();
            }
            EndCard("Panels");
            BeginCard();
            if (RibbonButton("Keybinds", Icon::Keyboard, "Change keyboard shortcuts")) OpenSettings("Keybinds");
            EndCard("Settings");
            break;
        case kTest:
            playCard();
            BeginCard();
            if (RibbonButton("Colliders", Icon::Colliders, "Show the physics shapes", m_showColliders)) m_showColliders = !m_showColliders;
            ImGui::SameLine();
            if (RibbonButton("Reload Shaders", Icon::Refresh, "Read all .vert and .frag files again")) { m_renderer.ReloadShaders(); m_vfx.ReloadShaders(); }
            ImGui::SameLine();
            if (RibbonButton("Reload UI", Icon::Refresh, tip(Action::ReloadUi))) RunAction(Action::ReloadUi);
            EndCard("Debug");
            BeginCard();
            if (RibbonButton("Export Game", Icon::Export, "Make a game folder anyone can play", false, 0, !m_isPlaying)) m_openExport = true;
            EndCard("Share");
            break;
        case kCollaborate: {
            const bool active = m_collab.IsActive();
            BeginCard();
            if (RibbonButton("Invite Friends", Icon::People, "Get a code to send to them", false, Color(kGreen), !active && m_project.IsOpen())) { HostTeamSession(true); m_focusTeamPanel = true; }
            ImGui::SameLine();
            if (RibbonButton("Join a Friend", Icon::Link, "Type the code you got", false, 0, !active)) m_openJoin = true;
            ImGui::SameLine();
            if (RibbonButton(m_collab.IsHost() ? "End Session" : "Leave", Icon::Leave, "Stop working together", false, 0, active)) LeaveTeamSession();
            EndCard("Session");
            BeginCard();
            if (RibbonButton("Team Panel", Icon::People, "Teammates, code and chat")) m_focusTeamPanel = true;
            if (m_collab.IsHost() && !m_collab.JoinCode().empty()) {
                ImGui::SameLine();
                if (RibbonButton((m_collab.JoinCode() + "###Code").c_str(), Icon::Copy, "Copy the code")) { ImGui::SetClipboardText(m_collab.JoinCode().c_str()); ShowPill("Code copied"); }
            }
            EndCard("Team");
            break;
        }
        case kTheme: {
            BeginCard();
            auto card = [&](const Theme& t) { // A small preview of the theme
                ImGui::PushID(t.name.c_str());
                const ImVec2 at = ImGui::GetCursorScreenPos(), size(88.0f * s, 56.0f * s);
                if (ImGui::InvisibleButton("##Theme", size)) { m_themes.Use(t); m_appearanceChanged = m_settingsChanged = true; }
                const bool current = t.name == m_themes.Current().name;
                const float glow = std::max(Animate(ImGui::GetItemID(), ImGui::IsItemHovered()) * 0.6f, current ? 1.0f : 0.0f);
                ImDrawList* d = ImGui::GetWindowDrawList();
                const ImVec2 high(at.x + size.x, at.y + size.y);
                d->AddRectFilled(at, high, ImGui::GetColorU32(t[ThemeColor::Window]), 6.0f * s);
                d->AddRectFilled(ImVec2(at.x + 6 * s, at.y + 6 * s), ImVec2(at.x + 60 * s, at.y + 30 * s), ImGui::GetColorU32(t[ThemeColor::Panel]), 3.0f * s);
                d->AddRectFilled(ImVec2(at.x + 10 * s, at.y + 11 * s), ImVec2(at.x + 40 * s, at.y + 14 * s), ImGui::GetColorU32(t[ThemeColor::Text]), 1.0f);
                d->AddRectFilled(ImVec2(at.x + 10 * s, at.y + 18 * s), ImVec2(at.x + 32 * s, at.y + 21 * s), ImGui::GetColorU32(t[ThemeColor::TextDim]), 1.0f);
                d->AddRectFilled(ImVec2(at.x + 65 * s, at.y + 6 * s), ImVec2(at.x + 82 * s, at.y + 16 * s), ImGui::GetColorU32(t[ThemeColor::Accent]), 3.0f * s);
                d->AddRectFilled(ImVec2(at.x + 65 * s, at.y + 20 * s), ImVec2(at.x + 82 * s, at.y + 30 * s), ImGui::GetColorU32(t[ThemeColor::Active]), 3.0f * s);
                const float fontSize = ImGui::GetFontSize() * 0.78f;
                d->PushClipRect(at, ImVec2(high.x - 4.0f * s, high.y), true);
                d->AddText(ImGui::GetFont(), fontSize, ImVec2(at.x + 6 * s, high.y - fontSize - 5.0f * s), ImGui::GetColorU32(t[ThemeColor::Text]), t.name.c_str());
                d->PopClipRect();
                d->AddRect(at, high, ImGui::GetColorU32(glow > 0.0f ? WithAlpha(accent, glow) : ImGui::GetStyleColorVec4(ImGuiCol_Border)), 6.0f * s, 0, (current ? 2.0f : 1.0f) * s);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", t.name.c_str());
                ImGui::PopID();
                ImGui::SameLine();
            };
            for (const Theme& t : ThemeManager::Presets()) card(t);
            for (const Theme& t : m_themes.Saved()) card(t);
            EndCard("Themes");
            BeginCard();
            if (RibbonButton("Customize", Icon::Palette, "Colors, rounding, see-through panels, font")) OpenSettings("Appearance");
            ImGui::SameLine();
            if (RibbonButton("Wallpaper", Icon::Picture, "Pictures and GIFs behind the panels")) OpenSettings("Backgrounds");
            ImGui::SameLine();
            if (RibbonButton("Keybinds", Icon::Keyboard, "Change keyboard shortcuts")) OpenSettings("Keybinds");
            EndCard("Settings");
            break;
        }
        default: break;
    }
    ImGui::Dummy(ImVec2(1.0f, 1.0f)); // So the last card can be scrolled into view
    ImGui::EndChild();
    ImGui::End();
}

// -----------------------------------------------------------------------------
// Inserting
// -----------------------------------------------------------------------------

void StudioApp::DrawClassPicker(entt::entity parent) {
    World& w = ActiveWorld();
    const bool light = m_themes.Current().IsLight(), firstFrame = ImGui::IsWindowAppearing();
    if (firstFrame) ImGui::SetKeyboardFocusHere();
    SearchField("Class", "Search", m_classFilter, 230.0f * UiScale());
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    bool first = true;
    for (const InsertableClass& c : kClasses) {
        if (!ContainsText(c.name, m_classFilter)) continue;
        if (parent != entt::null && parent == w.GetSoundService() && c.type != ClassType::Sound) continue;
        ImGui::PushID(c.name);
        IconText(IconFor(c.type), ImGui::GetColorU32(IconColor(c.type, light)));
        if (ImGui::Selectable(c.name, first && !m_classFilter.empty()) || (enter && first && !firstFrame)) {
            InsertEntity(c.type, parent != entt::null ? parent : Selected());
            if (parent != entt::null) m_explorerOpen[w.GetUuid(parent)] = true;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", c.what);
        ImGui::PopID();
        first = false;
    }
    if (first) ImGui::TextDisabled("Nothing found");
}

void StudioApp::DrawCommandPalette() {
    if (std::exchange(m_openPalette, false)) {
        m_paletteText.clear();
        m_paletteRow = 0;
        ImGui::OpenPopup("CommandPalette");
    }
    const ImGuiViewport* view = ImGui::GetMainViewport();
    const float s = UiScale();
    ImGui::SetNextWindowPos(ImVec2(view->GetCenter().x, view->WorkPos.y + 60.0f * s), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(520.0f * s, 0.0f));
    if (!ImGui::BeginPopup("CommandPalette", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) return;

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (SearchField("Command", "Insert something or run a command", m_paletteText, -1.0f)) m_paletteRow = 0;

    struct Row { std::string text, keys; Icon icon; ImU32 color; std::function<void()> run; };
    std::vector<Row> rows;
    const bool light = m_themes.Current().IsLight();
    for (const InsertableClass& c : kClasses) rows.push_back({std::string("Insert ") + c.name, "", IconFor(c.type), ImGui::GetColorU32(IconColor(c.type, light)), [this, type = c.type] { InsertEntity(type, Selected()); }});
    for (int i = 0; i < Keybinds::kCount; ++i) {
        const Action a = static_cast<Action>(i);
        if (a == Action::CommandPalette || a == Action::DragRotate || a == Action::DragTilt || !CanRun(a)) continue;
        rows.push_back({Keybinds::Info(a).label, m_keys.Text(a), Icon::None, 0, [this, a] { RunAction(a); }});
    }
    if (kShowThemeMenus) for (const Theme& t : ThemeManager::Presets()) rows.push_back({"Theme: " + t.name, "", Icon::Palette, 0, [this, t] { m_themes.Use(t); m_appearanceChanged = m_settingsChanged = true; }});
    rows.push_back({"Help: Copy AI Prompt", "", Icon::Copy, 0, [this] { ImGui::SetClipboardText(kAiContextMarkdown); ShowPill("AI Prompt copied to clipboard!"); }});
    if (!m_isPlaying && !IsGuest() && !m_paletteText.empty()) for (const std::string& path : m_project.ListScenes()) rows.push_back({"Open " + path, "", Icon::File, 0, [this, path] { OpenSceneGuarded(path); }});
    std::erase_if(rows, [&](const Row& r) { return !ContainsText(r.text, m_paletteText); });

    const int count = static_cast<int>(rows.size());
    bool moved = false;
    if (count > 0 && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) { m_paletteRow = (m_paletteRow + 1) % count; moved = true; }
    if (count > 0 && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) { m_paletteRow = (m_paletteRow + count - 1) % count; moved = true; }
    m_paletteRow = std::clamp(m_paletteRow, 0, std::max(count - 1, 0));
    std::function<void()> run;
    if (count > 0 && !ImGui::IsWindowAppearing() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) run = rows[static_cast<size_t>(m_paletteRow)].run;

    if (ImGui::BeginChild("Rows", ImVec2(0.0f, std::clamp(static_cast<float>(count), 1.0f, 14.0f) * ImGui::GetTextLineHeightWithSpacing() + 4.0f * s))) {
        for (int i = 0; i < count; ++i) {
            const Row& r = rows[static_cast<size_t>(i)];
            ImGui::PushID(i);
            IconText(r.icon, r.color ? r.color : ImGui::GetColorU32(ImGuiCol_TextDisabled));
            if (ImGui::Selectable(r.text.c_str(), i == m_paletteRow)) run = r.run;
            if (i == m_paletteRow && moved) ImGui::SetScrollHereY();
            if (!r.keys.empty()) {
                ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(r.keys.c_str()).x - 6.0f * s);
                ImGui::TextDisabled("%s", r.keys.c_str());
            }
            ImGui::PopID();
        }
        if (count == 0) ImGui::TextDisabled("Nothing found");
    }
    ImGui::EndChild();
    if (run || close) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (run && !close) run();
}

} // namespace velvet
