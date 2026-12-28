// StudioApp: the Script Editor and the Output panel.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cstdio>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "editor/ui/CodeColors.hpp"
#include "engine/core/Log.hpp"

namespace velvet {

namespace {

// A text field with colored code and line numbers. ImGui draws the text in one color, so its own is
// invisible and the colored one goes exactly on top. True while the field is in use.
bool CodeField(const char* id, std::string& text, CodeLanguage language, bool readOnly, const Theme& theme, ImFont* font, bool& changed) {
    ImGui::PushFont(font, 0.0f);
    const float fontSize = ImGui::GetFontSize(), digit = ImGui::CalcTextSize("0").x;
    const size_t lines = 1 + static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
    const float numbers = digit * static_cast<float>(std::max<size_t>(std::to_string(lines).size(), 3)) + 14.0f * UiScale();
    const ImVec2 start = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    ImGui::SetCursorScreenPos(ImVec2(start.x + numbers, start.y));

    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32_BLACK_TRANS);
    changed = ImGui::InputTextMultiline(id, &text, ImVec2(std::max(avail.x - numbers, 40.0f), std::max(avail.y, 40.0f)),
                                        ImGuiInputTextFlags_AllowTabInput | (readOnly ? ImGuiInputTextFlags_ReadOnly : 0));
    ImGui::PopStyleColor();
    const bool active = ImGui::IsItemActive();

    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiID fieldId = window->GetID(id);
    ImGuiWindow* field = nullptr;
    for (ImGuiWindow* child : window->DC.ChildWindows) if (child->ChildId == fieldId) field = child;
    if (field && field->WasActive) {
        const ImGuiInputTextState* state = ImGui::GetInputTextState(fieldId);
        const bool scrolled = state && (g.ActiveId == fieldId || g.ActiveId == ImGui::GetWindowScrollbarID(field, ImGuiAxis_Y));
        const ImVec2 origin(field->Pos.x + g.Style.FramePadding.x - (scrolled ? state->Scroll.x : 0.0f), field->Pos.y + g.Style.FramePadding.y - field->Scroll.y);
        const int first = std::max(static_cast<int>((field->Scroll.y - g.Style.FramePadding.y) / fontSize), 0);
        const int last = first + static_cast<int>(field->Size.y / fontSize) + 2;

        ImDrawList* draw = field->DrawList;
        draw->PushClipRect(field->InnerClipRect.Min, field->InnerClipRect.Max);
        int line = 0;
        float x = 0.0f;
        size_t counted = 0;
        ColorCode(text, language, [&](size_t begin, size_t end, ThemeColor color) {
            if (line > last) return;
            for (; counted < begin; ++counted) if (text[counted] == '\n') { ++line; x = 0.0f; }
            if (line < first || line > last) return;
            const float width = ImGui::CalcTextSize(text.data() + begin, text.data() + end).x;
            draw->AddText(ImVec2(origin.x + x, origin.y + static_cast<float>(line) * fontSize), ImGui::GetColorU32(theme[color]), text.data() + begin, text.data() + end);
            x += width;
        });
        draw->PopClipRect();

        // Line numbers beside it, the one with the cursor brighter
        const int cursorLine = active && state ? static_cast<int>(std::count(text.begin(), text.begin() + std::clamp<std::ptrdiff_t>(state->GetCursorPos(), 0, static_cast<std::ptrdiff_t>(text.size())), '\n')) : -1;
        ImDrawList* side = ImGui::GetWindowDrawList();
        side->PushClipRect(ImVec2(start.x, field->Pos.y), ImVec2(start.x + numbers, field->Pos.y + field->Size.y), true);
        for (int i = first; i <= std::min(last, static_cast<int>(lines) - 1); ++i) {
            char number[16];
            const int length = std::snprintf(number, sizeof(number), "%d", i + 1);
            side->AddText(ImVec2(start.x + numbers - 8.0f * UiScale() - digit * static_cast<float>(length), origin.y + static_cast<float>(i) * fontSize),
                          ImGui::GetColorU32(i == cursorLine ? ImGuiCol_Text : ImGuiCol_TextDisabled, i == cursorLine ? 1.0f : 0.7f), number);
        }
        side->PopClipRect();
    }
    ImGui::PopFont();
    return active;
}

} // namespace

void StudioApp::DrawScriptEditorPanel() {
    if (std::exchange(m_focusScriptEditor, false)) ImGui::SetNextWindowFocus();
    m_scriptEditorFocused = m_editingScriptText = false;
    if (!BeginPanel("Script Editor")) { ImGui::End(); return; }
    m_fieldsHovered |= ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    m_scriptEditorFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    World& w = ActiveWorld();
    auto& reg = w.Registry();
    auto view = reg.view<InstanceComponent, ScriptComponent>();
    const bool lightTheme = m_themes.Current().IsLight();

    // Scripts and ModuleScripts in the scene, then project files that are open
    auto drawPicker = [&](const char* current, ClassType activeType) {
        ImGui::AlignTextToFramePadding();
        IconText(IconFor(activeType), ImGui::GetColorU32(IconColor(activeType, lightTheme)));
        ImGui::SetNextItemWidth(220.0f * UiScale());
        if (!ImGui::BeginCombo("##ScriptPicker", current)) return;
        for (entt::entity e : view) {
            ImGui::PushID(static_cast<int>(static_cast<uint32_t>(e)));
            const auto& rowInst = view.get<InstanceComponent>(e);
            IconText(IconFor(rowInst.classType), ImGui::GetColorU32(IconColor(rowInst.classType, lightTheme)));
            if (ImGui::Selectable(rowInst.name.c_str(), m_activeFile < 0 && e == m_activeScript)) { m_activeScript = e; m_activeFile = -1; }
            ImGui::PopID();
        }
        if (!m_openFiles.empty()) ImGui::SeparatorText("Files");
        for (int i = 0; i < static_cast<int>(m_openFiles.size()); ++i) {
            const OpenTextFile& f = m_openFiles[static_cast<size_t>(i)];
            if (ImGui::Selectable((f.path + (f.text != f.saved ? " *" : "")).c_str(), i == m_activeFile)) m_activeFile = i;
        }
        ImGui::EndCombo();
    };
    auto drawLock = [](const CollabUser* user) {
        if (!user) return;
        ImGui::SameLine();
        ImGui::TextColored(IconColorOnTheme(ImVec4(user->color.r, user->color.g, user->color.b, 1.0f)), "%s is editing this", user->name.c_str());
    };
    auto drawText = [&](std::string& text, CodeLanguage language, const CollabUser* lockedBy) {
        // Another ID when read-only: a field that is in use keeps its own copy of the text
        bool changed = false;
        m_editingScriptText = CodeField(lockedBy ? "##Locked" : "##Text", text, language, lockedBy != nullptr, m_themes.Current(), m_fonts.code, changed);
        return changed;
    };
    auto drawFile = [&](OpenTextFile& f) {
        const bool changed = f.text != f.saved;
        const CollabUser* lockedBy = FileLockedByTeammate(f.path);
        ImGui::SameLine();
        ImGui::BeginDisabled(!changed || lockedBy);
        if (IconButton("Save", Icon::Save, "Save this file")) SaveTextFile(f);
        ImGui::EndDisabled();
        ImGui::SameLine(); ImGui::TextDisabled("%s%s", f.path.c_str(), changed ? " (not saved)" : "");
        drawLock(lockedBy);
        if (m_scriptEditorFocused && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) SaveTextFile(f);
        ImGui::PushID(f.path.c_str());
        drawText(f.text, LanguageOf(f.path), lockedBy);
        ImGui::PopID();
    };
    if (m_activeFile >= static_cast<int>(m_openFiles.size())) m_activeFile = -1;
    if (m_activeFile >= 0) {
        OpenTextFile& f = m_openFiles[static_cast<size_t>(m_activeFile)];
        drawPicker(f.path.c_str(), ClassType::Script);
        ImGui::SameLine();
        if (IconButton("Close", Icon::Close, f.text != f.saved ? "Save the file first" : "Close") && f.text == f.saved) {
            m_openFiles.erase(m_openFiles.begin() + m_activeFile);
            m_activeFile = -1;
        } else {
            drawFile(f);
        }
        ImGui::End();
        return;
    }
    if (!w.IsValid(m_activeScript) || !reg.all_of<ScriptComponent>(m_activeScript)) {
        m_activeScript = entt::null;
        for (entt::entity e : view) { m_activeScript = e; break; }
    }
    if (m_activeScript == entt::null) {
        ImGui::TextDisabled("No scripts yet.");
        if (ImGui::Button("New Script")) InsertEntity(ClassType::Script, Selected());
        ImGui::End();
        return;
    }

    auto& inst = reg.get<InstanceComponent>(m_activeScript);
    auto& sc = reg.get<ScriptComponent>(m_activeScript);
    drawPicker(inst.name.c_str(), inst.classType);
    const CollabUser* lockedBy = LockedByTeammate(m_activeScript);
    ImGui::SameLine();
    if (inst.classType == ClassType::Script) {
        ImGui::BeginDisabled(lockedBy != nullptr);
        if (ToggleSwitch("Enabled", sc.enabled)) m_editName = "Change Enabled";
        ImGui::EndDisabled();
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("ModuleScript");
    }
    if (!sc.filePath.empty()) { // The code lives in a project file
        const int index = LoadTextFile(sc.filePath);
        if (index >= 0) { drawFile(m_openFiles[static_cast<size_t>(index)]); ImGui::End(); return; }
        ImGui::TextColored(IconColorOnTheme(ImVec4(0.98f, 0.45f, 0.45f, 1.0f)), "%s is missing. Fix External File in Properties.", sc.filePath.c_str());
        if (ImGui::Button("Use the Script's Own Code")) { sc.filePath.clear(); m_editName = "Change External File"; }
        ImGui::End();
        return;
    }
    drawLock(lockedBy);
    ImGui::PushID(reinterpret_cast<const void*>(static_cast<uintptr_t>(w.GetUuid(m_activeScript))));
    if (drawText(sc.source, CodeLanguage::Luau, lockedBy)) m_editName = "Edit script";
    ImGui::PopID();
    ImGui::End();
}

void StudioApp::DrawOutputConsolePanel() {
    if (!BeginPanel("Output")) { ImGui::End(); return; }
    const float s = UiScale();
    if (IconButton("Clear", Icon::Delete, "Clear")) Logger::Clear();
    ImGui::SameLine();
    ToggleSwitch("Auto-scroll", m_consoleAutoScroll);

    const float footer = ImGui::GetFrameHeightWithSpacing() + 4.0f * s;
    ImGui::PushFont(m_fonts.code, 0.0f);
    if (ImGui::BeginChild("OutputScroll", ImVec2(0.0f, -footer), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
        for (const auto& entry : Logger::Snapshot()) {
            const bool plain = entry.level != LogLevel::Warning && entry.level != LogLevel::Error;
            const ImVec4 color = entry.level == LogLevel::Error ? ImVec4(0.98f, 0.42f, 0.42f, 1.0f) : ImVec4(0.98f, 0.78f, 0.30f, 1.0f);
            if (!plain) ImGui::PushStyleColor(ImGuiCol_Text, IconColorOnTheme(color));
            ImGui::TextUnformatted(entry.message.c_str(), entry.message.c_str() + entry.message.size());
            if (!plain) ImGui::PopStyleColor();
        }
        if (m_consoleAutoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 10.0f) ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();

    ImGui::SetNextItemWidth(-64.0f * s);
    bool run = ImGui::InputTextWithHint("##CommandBar", "Run a Luau command during Play", &m_consoleCommand, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopFont();
    ImGui::SameLine();
    run |= ImGui::Button("Run", ImVec2(-1.0f, 0.0f));
    if (run && !m_consoleCommand.empty()) {
        Logger::Info("> " + m_consoleCommand);
        m_lua.ExecuteSnippet(m_consoleCommand);
        m_consoleCommand.clear();
    }
    ImGui::End();
}

} // namespace velvet
