// StudioApp: settings.json, the Settings window (themes, backgrounds, shortcuts) and what they change.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <sstream>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"

namespace velvet {

namespace {

std::filesystem::path SettingsPath() { return GetStudioConfigDir() / "settings.json"; }
std::filesystem::path KeybindsPath() { return GetStudioConfigDir() / "keybinds.json"; }
std::filesystem::path ThemesPath() { return GetStudioConfigDir() / "themes"; }

constexpr const char* kFitNames[] = {"Cover", "Stretch", "Tile"};

// Windows that have a background of their own
constexpr std::pair<const char*, BackgroundSlot> kPanelSlots[] = {
    {"Project Hub", BackgroundSlot::Hub}, {"Explorer", BackgroundSlot::Explorer}, {"Properties", BackgroundSlot::Properties},
    {"Script Editor", BackgroundSlot::ScriptEditor}, {"Output", BackgroundSlot::Output}, {"Asset Browser", BackgroundSlot::AssetBrowser},
    {"Team Create", BackgroundSlot::TeamCreate},
};

bool Percent(const char* label, float& value, float low = 0.0f, float high = 1.0f) {
    float percent = value * 100.0f;
    if (!ImGui::SliderFloat(label, &percent, low * 100.0f, high * 100.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) return false;
    value = percent / 100.0f;
    return true;
}

} // namespace

// -----------------------------------------------------------------------------
// settings.json
// -----------------------------------------------------------------------------

void StudioApp::LoadSettings() {
    m_themes.LoadSaved(ThemesPath());
    if (!m_keys.Load(KeybindsPath())) Logger::Warn("keybinds.json could not be read. Using the usual shortcuts.");

    std::string text;
    JsonValue root;
    if (!ReadFile(SettingsPath(), text)) return;
    JsonParser parser(text);
    if (!parser.Parse(root)) { Logger::Warn("settings.json could not be read. Using the usual settings."); return; }

    if (const JsonValue* theme = root.Get("theme")) {
        Theme t = m_themes.Current();
        if (const JsonValue* name = theme->Get("name")) for (const Theme& preset : ThemeManager::Presets()) if (preset.name == name->AsStr("")) t = preset;
        ThemeManager::FromJson(*theme, t);
        m_themes.Use(t);
    }
    auto number = [](const JsonValue* json, const char* key, float& value, float low, float high) {
        if (const JsonValue* j = json ? json->Get(key) : nullptr) value = std::clamp(j->AsFloat(value), low, high);
    };
    auto boolean = [](const JsonValue* json, const char* key, bool& value) { if (const JsonValue* j = json ? json->Get(key) : nullptr) value = j->AsBool(value); };
    number(&root, "uiScale", m_interfaceScale, 0.75f, 2.0f);
    number(&root, "fontSize", m_fontSize, 11.0f, 24.0f);
    if (const JsonValue* j = root.Get("fontFile")) m_fontPath = j->AsStr("");

    const JsonValue* tools = root.Get("tools");
    number(tools, "moveSnap", m_moveSnap, 0.0f, 100.0f);
    number(tools, "rotateSnap", m_rotateSnap, 0.0f, 180.0f);
    boolean(tools, "localSpace", m_localSpace);
    boolean(tools, "collisions", m_collisions);

    const JsonValue* backgrounds = root.Get("backgrounds");
    for (size_t i = 0; backgrounds && i < AnimatedBackgrounds::kSlots; ++i) {
        const BackgroundSlot slot = static_cast<BackgroundSlot>(i);
        const JsonValue* j = backgrounds->Get(AnimatedBackgrounds::Id(slot));
        if (!j) continue;
        BackgroundSettings& b = m_backgrounds.Settings(slot);
        if (const JsonValue* v = j->Get("file")) b.path = v->AsStr("");
        number(j, "opacity", b.opacity, 0.0f, 1.0f);
        number(j, "darken", b.darken, 0.0f, 1.0f);
        number(j, "speed", b.speed, 0.25f, 2.0f);
        if (const JsonValue* v = j->Get("tint"); v && v->arr.size() == 3) for (size_t c = 0; c < 3; ++c) (&b.tint.x)[c] = std::clamp(v->arr[c].AsFloat(0.0f), 0.0f, 1.0f);
        if (const JsonValue* v = j->Get("fit")) for (size_t f = 0; f < std::size(kFitNames); ++f) if (v->AsStr("") == kFitNames[f]) b.fit = static_cast<FitMode>(f);
        if (const JsonValue* v = j->Get("maxHeight")) b.maxHeight = v->AsInt(720) > 720 ? 1080 : 720;
    }
}

void StudioApp::SaveSettings() {
    std::ostringstream os;
    os << "{\n  \"theme\": " << ThemeManager::ToJson(m_themes.Current(), "  ") << ",\n"
       << "  \"uiScale\": " << JsonNumber(m_interfaceScale) << ",\n  \"fontSize\": " << JsonNumber(m_fontSize) << ",\n  \"fontFile\": " << JsonEscape(m_fontPath) << ",\n"
       << "  \"tools\": { \"moveSnap\": " << JsonNumber(m_moveSnap) << ", \"rotateSnap\": " << JsonNumber(m_rotateSnap)
       << ", \"localSpace\": " << (m_localSpace ? "true" : "false") << ", \"collisions\": " << (m_collisions ? "true" : "false") << " },\n  \"backgrounds\": {";
    bool first = true;
    for (size_t i = 0; i < AnimatedBackgrounds::kSlots; ++i) {
        const BackgroundSlot slot = static_cast<BackgroundSlot>(i);
        const BackgroundSettings& b = m_backgrounds.Settings(slot);
        if (b == BackgroundSettings{}) continue;
        os << (first ? "\n" : ",\n") << "    " << JsonEscape(AnimatedBackgrounds::Id(slot)) << ": { \"file\": " << JsonEscape(b.path)
           << ", \"opacity\": " << JsonNumber(b.opacity) << ", \"darken\": " << JsonNumber(b.darken)
           << ", \"tint\": [" << JsonNumber(b.tint.x) << ", " << JsonNumber(b.tint.y) << ", " << JsonNumber(b.tint.z) << "]"
           << ", \"fit\": \"" << kFitNames[static_cast<size_t>(b.fit)] << "\", \"speed\": " << JsonNumber(b.speed) << ", \"maxHeight\": " << b.maxHeight << " }";
        first = false;
    }
    os << (first ? "}\n}\n" : "\n  }\n}\n");
    if (!WriteFileAtomic(SettingsPath(), os.str())) Logger::Warn("Could not save the settings.");
}

// -----------------------------------------------------------------------------
// Look
// -----------------------------------------------------------------------------

void StudioApp::ApplyAppearance() {
    float x = 1.0f, y = 1.0f;
#ifndef __APPLE__ // There, sizes are in points already
    glfwGetWindowContentScale(m_window, &x, &y);
#endif
    const float scale = std::clamp(x, 0.5f, 4.0f) * m_interfaceScale;
    if (!m_appearanceChanged && !m_fontChanged && scale == UiScale()) return; // Also when the window moves to another monitor
    m_appearanceChanged = false;
    if (std::exchange(m_fontChanged, false)) {
        m_fontNote = m_fonts.Load(m_fontPath);
        if (!m_fontNote.empty()) m_fontPath.clear();
    }
    SetUiScale(scale);
    ImGuiStyle& style = ImGui::GetStyle();
    style.FontSizeBase = m_fontSize;
    style.FontScaleMain = 1.0f;
    style.FontScaleDpi = scale;
    m_themes.Apply(style, scale);
}

void StudioApp::DrawWallpaper(float dt) {
    // Standing still costs nothing: the game gets all of the PC while playing
    const bool minimized = glfwGetWindowAttrib(m_window, GLFW_ICONIFIED) != 0;
    m_backgrounds.Update(dt, m_isPlaying || minimized);
    const ImGuiViewport* view = ImGui::GetMainViewport();
    m_backgrounds.Draw(ImGui::GetBackgroundDrawList(), BackgroundSlot::Studio, view->Pos, ImVec2(view->Pos.x + view->Size.x, view->Pos.y + view->Size.y));
}

bool StudioApp::BeginPanel(const char* name, ImGuiWindowFlags flags) {
    if (!ImGui::Begin(name, nullptr, flags)) return false;
    for (const auto& [panel, slot] : kPanelSlots) {
        if (std::string_view(panel) != name || !m_backgrounds.IsReady(slot)) continue;
        const ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImVec2 low(window->Pos.x, window->Pos.y + window->TitleBarHeight + window->MenuBarHeight), high(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(low, high);
        m_backgrounds.Draw(draw, slot, low, high);
        draw->PopClipRect();
    }
    return true;
}

// -----------------------------------------------------------------------------
// Settings window
// -----------------------------------------------------------------------------

void StudioApp::DrawSettingsWindow() {
    if (!m_showSettings) { m_rebinding = -1; return; }
    const float s = UiScale();
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(760.0f * s, view->WorkSize.x * 0.95f), std::min(620.0f * s, view->WorkSize.y * 0.9f)), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(view->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!m_settingsTab.empty()) ImGui::SetNextWindowFocus();
    // Never see-through, so it stays readable whatever is being tried out
    ImVec4 solid = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    solid.w = 1.0f;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, solid);
    const bool open = ImGui::Begin("Settings", &m_showSettings, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    if (open && ImGui::BeginTabBar("Tabs")) {
        const std::string wanted = std::exchange(m_settingsTab, {});
        auto tab = [&](const char* name, auto&& draw) {
            if (!ImGui::BeginTabItem(name, nullptr, wanted == name ? ImGuiTabItemFlags_SetSelected : 0)) return;
            if (ImGui::BeginChild("Content")) { ImGui::Spacing(); draw(); }
            ImGui::EndChild();
            ImGui::EndTabItem();
        };
        bool keybinds = false;
        if (kShowThemeMenus) {
            tab("Appearance", [&] { DrawAppearanceTab(); });
            tab("Backgrounds", [&] { DrawBackgroundsTab(); });
        }
        tab("Keybinds", [&] { keybinds = true; DrawKeybindsTab(); });
        if (!keybinds) m_rebinding = -1;
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void StudioApp::DrawAppearanceTab() {
    const float s = UiScale();
    Theme& theme = m_themes.Current();
    bool changed = false;

    // --- Which theme ---
    ImGui::SetNextItemWidth(260.0f * s);
    if (ImGui::BeginCombo("Theme", (theme.name + (m_themes.IsChanged() ? " (changed)" : "")).c_str())) {
        auto entry = [&](const Theme& t) {
            const bool current = t.name == theme.name;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float size = ImGui::GetFontSize();
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + size * 0.5f, at.y + size * 0.5f), size * 0.42f, ImGui::GetColorU32(t[ThemeColor::Accent]), 20);
            ImGui::Dummy(ImVec2(size, size));
            ImGui::SameLine();
            if (ImGui::Selectable(t.name.c_str(), current)) { m_themes.Use(Theme(t)); changed = true; m_themeNote.clear(); }
        };
        for (const Theme& t : ThemeManager::Presets()) entry(t);
        if (!m_themes.Saved().empty()) ImGui::SeparatorText("Yours");
        for (size_t i = 0; i < m_themes.Saved().size(); ++i) entry(m_themes.Saved()[i]);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_themes.IsChanged());
    if (ImGui::Button("Undo Changes")) {
        const std::string name = theme.name;
        for (const auto* list : {&ThemeManager::Presets(), &m_themes.Saved()}) for (const Theme& t : *list) if (t.name == name) { m_themes.Use(Theme(t)); changed = true; break; }
    }
    ImGui::EndDisabled();

    ImGui::SetNextItemWidth(260.0f * s);
    ImGui::InputTextWithHint("##ThemeName", "Name for your own theme", &m_themeName);
    ImGui::SameLine();
    ImGui::BeginDisabled(m_themeName.empty());
    if (ImGui::Button("Save as Mine")) {
        std::string error;
        if (m_themes.SaveAs(m_themeName, error)) { m_themeNote = "Saved."; m_themeName.clear(); changed = true; } else m_themeNote = error;
    }
    ImGui::EndDisabled();
    const bool mine = std::any_of(m_themes.Saved().begin(), m_themes.Saved().end(), [&](const Theme& t) { return t.name == m_themes.Current().name; });
    if (mine) {
        ImGui::SameLine();
        if (ImGui::Button("Delete")) ImGui::OpenPopup("DeleteTheme");
        if (ImGui::BeginPopup("DeleteTheme")) {
            ImGui::Text("Delete \"%s\"?", m_themes.Current().name.c_str());
            if (ImGui::Button("Delete It")) {
                m_themeNote = m_themes.DeleteSaved(m_themes.Current().name) ? "Deleted." : "Could not delete it.";
                m_themes.Use(ThemeManager::Presets().front());
                changed = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    if (HasFileDialogs()) {
        ImGui::SameLine();
        if (ImGui::Button("Open File...")) {
            if (const auto file = PickThemeFile(); !file.empty()) {
                Theme loaded;
                std::string error;
                if (ThemeManager::Load(file, loaded, error)) { m_themes.Use(loaded); m_themeNote = "Opened. Save it as yours to keep it in the list."; changed = true; } else m_themeNote = error;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Save File...")) {
            if (const auto file = PickThemeSaveFile(m_themes.Current().name); !file.empty()) m_themeNote = ThemeManager::Save(file, m_themes.Current()) ? "Saved. Send the file to a friend to share the theme." : "Could not save the file.";
        }
    }
    if (!m_themeNote.empty()) ImGui::TextDisabled("%s", m_themeNote.c_str());

    // --- Text and size ---
    ImGui::SeparatorText("Text and Size");
    ImGui::PushItemWidth(260.0f * s);
    // Applied when let go: the slider would move away under the mouse otherwise
    static float scale = 0.0f, fontSize = 0.0f; // Only while dragging
    float shownScale = scale > 0.0f ? scale : m_interfaceScale, shownFont = fontSize > 0.0f ? fontSize : m_fontSize;
    if (Percent("UI Scale", shownScale, 0.75f, 2.0f)) scale = shownScale;
    if (ImGui::IsItemDeactivated() && scale > 0.0f) { m_interfaceScale = scale; scale = 0.0f; changed = true; }
    if (ImGui::SliderFloat("Font Size", &shownFont, 11.0f, 24.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp)) fontSize = shownFont;
    if (ImGui::IsItemDeactivated() && fontSize > 0.0f) { m_fontSize = std::round(fontSize); fontSize = 0.0f; changed = true; }
    if (HasFileDialogs()) {
        if (ImGui::Button(m_fontPath.empty() ? "Choose Font (.ttf)..." : PathToUtf8(PathFromUtf8(m_fontPath).filename()).c_str(), ImVec2(260.0f * s, 0.0f))) {
            if (const auto file = PickFontFile(); !file.empty()) { m_fontPath = PathToUtf8(file); m_fontChanged = changed = true; }
        }
    } else if (ImGui::InputTextWithHint("Font File", "/path/to/font.ttf", &m_fontPath, ImGuiInputTextFlags_EnterReturnsTrue)) {
        m_fontChanged = changed = true;
    }
    if (!m_fontPath.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Use Standard Font")) { m_fontPath.clear(); m_fontChanged = changed = true; }
    }
    if (!m_fontNote.empty()) ImGui::TextColored(IconColorOnTheme(ImVec4(1.0f, 0.55f, 0.45f, 1.0f)), "%s", m_fontNote.c_str());

    // --- Shape ---
    ImGui::SeparatorText("Shape");
    Theme& t = m_themes.Current();
    changed |= Percent("Panel Opacity", t.panelOpacity, ThemeManager::kMinOpacity, 1.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Lower it to see the wallpaper through the panels");
    changed |= ImGui::SliderFloat("Window Rounding", &t.windowRounding, 0.0f, 20.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
    changed |= ImGui::SliderFloat("Button Rounding", &t.frameRounding, 0.0f, 16.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
    changed |= ImGui::SliderFloat("Panel Padding", &t.panelPadding, 2.0f, 20.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
    changed |= ImGui::SliderFloat("Border Thickness", &t.borderThickness, 0.0f, 3.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopItemWidth();

    // --- Colors ---
    auto colors = [&](const char* title, ThemeColor from, ThemeColor to) {
        ImGui::SeparatorText(title);
        if (!ImGui::BeginTable(title, 2)) return;
        for (int i = static_cast<int>(from); i <= static_cast<int>(to); ++i) {
            const ThemeColor color = static_cast<ThemeColor>(i);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(130.0f * s);
            changed |= ImGui::ColorEdit3(ThemeManager::ColorLabel(color), &t[color].x, ImGuiColorEditFlags_DisplayHex);
        }
        ImGui::EndTable();
    };
    colors("Colors", ThemeColor::Accent, ThemeColor::TextDim);
    colors("Script Editor", ThemeColor::CodeKeyword, ThemeColor::CodeFunction);
    if (changed) m_appearanceChanged = m_settingsChanged = true;
}

void StudioApp::DrawBackgroundsTab() {
    const float s = UiScale();
    if (ImGui::BeginChild("Slots", ImVec2(170.0f * s, 0.0f), ImGuiChildFlags_Borders)) {
        for (int i = 0; i < static_cast<int>(AnimatedBackgrounds::kSlots); ++i) {
            const BackgroundSlot slot = static_cast<BackgroundSlot>(i);
            const bool used = !m_backgrounds.Settings(slot).path.empty();
            ImGui::PushID(i);
            IconText(Icon::Picture, ImGui::GetColorU32(used ? ImGuiCol_CheckMark : ImGuiCol_TextDisabled, used ? 1.0f : 0.4f));
            if (ImGui::Selectable(AnimatedBackgrounds::Label(slot), i == m_backgroundSlot)) m_backgroundSlot = i;
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (!ImGui::BeginChild("Slot")) { ImGui::EndChild(); return; }

    const BackgroundSlot slot = static_cast<BackgroundSlot>(m_backgroundSlot);
    BackgroundSettings& b = m_backgrounds.Settings(slot);
    const BackgroundSettings before = b;
    ImGui::PushID(m_backgroundSlot);
    ImGui::PushFont(m_fonts.bold, 0.0f);
    ImGui::TextUnformatted(AnimatedBackgrounds::Label(slot));
    ImGui::PopFont();

    const float width = std::min(ImGui::GetContentRegionAvail().x, 400.0f * s);
    const ImVec2 at = ImGui::GetCursorScreenPos(), size(width, width * 9.0f / 16.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), ImGui::GetColorU32(ImGuiCol_FrameBg), 6.0f * s);
    if (!m_backgrounds.Draw(draw, slot, at, ImVec2(at.x + size.x, at.y + size.y), 6.0f * s)) {
        const std::string status = b.path.empty() ? "No picture" : m_backgrounds.Status(slot);
        const ImVec2 text = ImGui::CalcTextSize(status.c_str());
        draw->AddText(ImVec2(at.x + (size.x - text.x) * 0.5f, at.y + (size.y - text.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled), status.c_str());
    } else {
        draw->AddText(ImVec2(at.x + 12.0f * s, at.y + 10.0f * s), ImGui::GetColorU32(ImGuiCol_Text), "Can you read this well?");
    }
    ImGui::Dummy(size);
    if (m_backgrounds.IsReady(slot)) ImGui::TextDisabled("%s", m_backgrounds.Status(slot).c_str());

    if (HasFileDialogs()) {
        if (ImGui::Button("Choose GIF or Picture...")) if (const auto file = PickPictureFile(); !file.empty()) b.path = PathToUtf8(file);
    } else {
        ImGui::InputTextWithHint("File", "/path/to/picture.gif", &b.path, ImGuiInputTextFlags_EnterReturnsTrue);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(b.path.empty());
    if (ImGui::Button("Remove")) b.path.clear();
    ImGui::EndDisabled();

    ImGui::PushItemWidth(240.0f * s);
    Percent("Opacity", b.opacity);
    Percent("Darken", b.darken);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Covers the picture with the color below, so text stays readable");
    ImGui::ColorEdit3("Tint", &b.tint.x, ImGuiColorEditFlags_DisplayHex);
    int fit = static_cast<int>(b.fit);
    if (ImGui::Combo("Fit", &fit, kFitNames, static_cast<int>(std::size(kFitNames)))) b.fit = static_cast<FitMode>(fit);
    ImGui::SliderFloat("GIF Speed", &b.speed, 0.25f, 2.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    int quality = b.maxHeight > 720 ? 1 : 0;
    if (ImGui::Combo("GIF Quality", &quality, "720p (faster)\0" "1080p\0")) b.maxHeight = quality == 1 ? 1080 : 720;
    ImGui::PopItemWidth();
    ImGui::TextDisabled("GIFs pause while you play or when Studio is minimized.");
    ImGui::PopID();

    if (!(b == before)) {
        m_settingsChanged = true;
        // A wallpaper behind solid panels could not be seen
        if (slot == BackgroundSlot::Studio && !b.path.empty() && b.path != before.path && m_themes.Current().panelOpacity > 0.9f) {
            m_themes.Current().panelOpacity = 0.8f;
            m_appearanceChanged = true;
        }
    }
    ImGui::EndChild();
}

void StudioApp::DrawKeybindsTab() {
    const float s = UiScale();
    ImGui::TextDisabled("Click a shortcut and press the new keys. Escape cancels, right-click removes it.");
    ImGui::SameLine();
    if (ImGui::Button("Reset All")) ImGui::OpenPopup("ResetKeys");
    bool changed = false;
    if (ImGui::BeginPopup("ResetKeys")) {
        ImGui::TextUnformatted("Put all shortcuts back?");
        if (ImGui::Button("Reset All")) { m_keys.ResetAll(); changed = true; m_rebindNote.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    if (!m_rebindNote.empty()) ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_CheckMark), "%s", m_rebindNote.c_str());

    if (m_rebinding >= 0) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            m_rebinding = -1;
        } else if (const ImGuiKeyChord chord = Keybinds::PressedChord(); chord != 0) {
            const Action action = static_cast<Action>(m_rebinding / 2);
            const Action previous = m_keys.Set(action, m_rebinding % 2, chord);
            m_rebindNote = previous == Action::Count ? "" : Keybinds::ChordToText(chord) + " was \"" + Keybinds::Info(previous).label + "\" before.";
            m_rebinding = -1;
            changed = true;
        }
    }

    const char* group = "";
    bool open = false;
    for (int i = 0; i < Keybinds::kCount; ++i) {
        const Action action = static_cast<Action>(i);
        const ActionInfo& info = Keybinds::Info(action);
        if (std::string_view(info.group) != group) {
            if (open) ImGui::EndTable();
            group = info.group;
            ImGui::SeparatorText(group);
            open = ImGui::BeginTable(group, 4, ImGuiTableFlags_RowBg);
            if (open) {
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
                for (int slot = 0; slot < 2; ++slot) ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthFixed, 150.0f * s);
                ImGui::TableSetupColumn("Reset", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
            }
        }
        if (!open) continue;
        ImGui::PushID(i);
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(info.label);
        for (int slot = 0; slot < 2; ++slot) {
            ImGui::TableNextColumn();
            ImGui::PushID(slot);
            const bool waiting = m_rebinding == i * 2 + slot;
            const ImGuiKeyChord chord = m_keys.Get(action)[static_cast<size_t>(slot)];
            if (waiting) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            else if (chord == 0) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            const std::string label = waiting ? "Press keys..." : chord != 0 ? Keybinds::ChordToText(chord) : "-";
            if (ImGui::Button((label + "###Keys").c_str(), ImVec2(-1.0f, 0.0f))) { m_rebinding = i * 2 + slot; m_rebindNote.clear(); }
            if (waiting || chord == 0) ImGui::PopStyleColor();
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && chord != 0) { m_keys.Set(action, slot, 0); m_rebinding = -1; changed = true; }
            ImGui::PopID();
        }
        ImGui::TableNextColumn();
        if (m_keys.Get(action) != info.defaults && IconButton("Reset", Icon::Reset, "Back to the usual keys")) {
            m_keys.Reset(action);
            changed = true;
        }
        ImGui::PopID();
    }
    if (open) ImGui::EndTable();
    if (changed && !m_keys.Save(KeybindsPath())) m_rebindNote = "Could not save keybinds.json.";
}

} // namespace velvet
