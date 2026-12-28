#pragma once

// Every keyboard shortcut of Studio. Changed in Settings > Keybinds and kept in
// %APPDATA%/StudioVelvet/keybinds.json.

#include <array>
#include <filesystem>
#include <string>

#include <imgui.h>

namespace velvet {

enum class Action {
    ToolSelect, ToolMove, ToolScale, ToolRotate, ToggleSpace, ToggleCollisions, RotateSelection, TiltSelection, DragRotate, DragTilt,
    Undo, Redo, Cut, Copy, Paste, PasteInto, Duplicate, Delete, SelectAll, Group, Ungroup, Rename,
    FocusSelection,
    Play, Stop, Save, SaveAs, CommandPalette, Settings, ReloadUi, Performance, BrushSmaller, BrushLarger,
    Count
};

struct ActionInfo {
    const char* id;    // In keybinds.json
    const char* label;
    const char* group;
    std::array<ImGuiKeyChord, 2> defaults;
    bool whileTyping;  // Also works from a text field (never with a plain letter)
    bool repeats;      // While held
};

class Keybinds {
public:
    static constexpr int kCount = static_cast<int>(Action::Count);
    using Chords = std::array<ImGuiKeyChord, 2>; // The usual one and an alternative. 0 = none

    Keybinds() { ResetAll(); }
    static const ActionInfo& Info(Action action);

    bool Load(const std::filesystem::path& file); // False if there is a file but it cannot be read
    bool Save(const std::filesystem::path& file) const;

    const Chords& Get(Action action) const { return m_chords[static_cast<size_t>(action)]; }
    // Takes the keys away from another action that had them. Returns that action, or Count.
    Action Set(Action action, int slot, ImGuiKeyChord chord);
    void Reset(Action action);
    void ResetAll();

    std::string Text(Action action) const; // "Ctrl+D" for menus and tooltips, "" if none
    bool IsPressed(Action action, bool typing) const;

    static std::string ChordToText(ImGuiKeyChord chord);
    static ImGuiKeyChord ChordFromText(const std::string& text); // 0 if not understood
    static ImGuiKeyChord PressedChord();                          // Keys pressed this frame, for rebinding

private:
    static bool SafeWhileTyping(ImGuiKeyChord chord);
    std::array<Chords, static_cast<size_t>(kCount)> m_chords{};
};

} // namespace velvet
