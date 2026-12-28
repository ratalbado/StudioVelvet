#include "editor/building/Keybinds.hpp"

#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Paths.hpp"

namespace velvet {

namespace {

constexpr ImGuiKeyChord kCtrl = ImGuiMod_Ctrl, kShift = ImGuiMod_Shift;

// In the order of the enum
constexpr ActionInfo kActions[] = {
    {"Select",           "Select tool",              "Tools", {kCtrl | ImGuiKey_1, 0}, false, false},
    {"Move",             "Move tool",                "Tools", {kCtrl | ImGuiKey_2, ImGuiKey_W}, false, false},
    {"Scale",            "Scale tool",               "Tools", {kCtrl | ImGuiKey_3, ImGuiKey_R}, false, false},
    {"Rotate",           "Rotate tool",              "Tools", {kCtrl | ImGuiKey_4, ImGuiKey_E}, false, false},
    {"ToggleSpace",      "Local / World axes",       "Tools", {kCtrl | ImGuiKey_L, 0}, false, false},
    {"ToggleCollisions", "Collisions on / off",      "Tools", {0, 0}, false, false},
    {"RotateSelection",  "Turn 90 degrees",          "Tools", {kCtrl | ImGuiKey_R, 0}, false, false},
    {"TiltSelection",    "Tilt 90 degrees",          "Tools", {kCtrl | ImGuiKey_T, 0}, false, false},
    {"DragRotate",       "Turn while dragging",      "Tools", {ImGuiKey_R, 0}, false, false},
    {"DragTilt",         "Tilt while dragging",      "Tools", {ImGuiKey_T, 0}, false, false},
    {"Undo",             "Undo",                     "Edit",  {kCtrl | ImGuiKey_Z, 0}, false, true},
    {"Redo",             "Redo",                     "Edit",  {kCtrl | ImGuiKey_Y, kCtrl | kShift | ImGuiKey_Z}, false, true},
    {"Cut",              "Cut",                      "Edit",  {kCtrl | ImGuiKey_X, 0}, false, false},
    {"Copy",             "Copy",                     "Edit",  {kCtrl | ImGuiKey_C, 0}, false, false},
    {"Paste",            "Paste",                    "Edit",  {kCtrl | ImGuiKey_V, 0}, false, false},
    {"PasteInto",        "Paste into selected",      "Edit",  {kCtrl | kShift | ImGuiKey_V, 0}, false, false},
    {"Duplicate",        "Duplicate",                "Edit",  {kCtrl | ImGuiKey_D, 0}, false, false},
    {"Delete",           "Delete",                   "Edit",  {ImGuiKey_Delete, ImGuiKey_Backspace}, false, false},
    {"SelectAll",        "Select all",               "Edit",  {kCtrl | ImGuiKey_A, 0}, false, false},
    {"Group",            "Group into a Folder",      "Edit",  {kCtrl | ImGuiKey_G, 0}, false, false},
    {"Ungroup",          "Ungroup",                  "Edit",  {kCtrl | ImGuiKey_U, 0}, false, false},
    {"Rename",           "Rename",                   "Edit",  {ImGuiKey_F2, 0}, false, false},
    {"Focus",            "Zoom to selection",        "View",  {ImGuiKey_F, 0}, false, false},
    {"Play",             "Play / stop",              "Studio", {ImGuiKey_F5, 0}, true, false},
    {"Stop",             "Stop",                     "Studio", {kShift | ImGuiKey_F5, 0}, true, false},
    {"Save",             "Save",                     "Studio", {kCtrl | ImGuiKey_S, 0}, true, false},
    {"SaveAs",           "Save as",                  "Studio", {kCtrl | kShift | ImGuiKey_S, 0}, true, false},
    {"CommandPalette",   "Quick insert / commands",  "Studio", {kCtrl | kShift | ImGuiKey_P, 0}, true, false},
    {"Settings",         "Settings",                 "Studio", {kCtrl | ImGuiKey_Comma, 0}, false, false},
    {"ReloadUi",         "Reload game UI",           "Studio", {kCtrl | kShift | ImGuiKey_R, 0}, false, false},
    {"Performance",      "Performance numbers",      "View",  {ImGuiKey_F3, 0}, true, false},
    {"BrushSmaller",     "Smaller terrain brush",    "Tools", {ImGuiKey_LeftBracket, 0}, false, true},
    {"BrushLarger",      "Larger terrain brush",     "Tools", {ImGuiKey_RightBracket, 0}, false, true},
};
static_assert(std::size(kActions) == static_cast<size_t>(Action::Count));

bool IsModifier(ImGuiKey key) {
    return (key >= ImGuiKey_LeftCtrl && key <= ImGuiKey_RightSuper) || (key >= ImGuiKey_ReservedForModCtrl && key <= ImGuiKey_ReservedForModSuper);
}
bool IsKeyboardKey(ImGuiKey key) { return key >= ImGuiKey_Tab && key < ImGuiKey_GamepadStart && !IsModifier(key); }

} // namespace

const ActionInfo& Keybinds::Info(Action action) { return kActions[static_cast<size_t>(action)]; }

void Keybinds::Reset(Action action) {
    const auto defaults = Info(action).defaults;
    for (int slot = 0; slot < 2; ++slot) if (defaults[static_cast<size_t>(slot)] != 0) Set(action, slot, defaults[static_cast<size_t>(slot)]);
    m_chords[static_cast<size_t>(action)] = defaults;
}
void Keybinds::ResetAll() { for (size_t i = 0; i < m_chords.size(); ++i) m_chords[i] = kActions[i].defaults; }

Action Keybinds::Set(Action action, int slot, ImGuiKeyChord chord) {
    // The two "while dragging" keys only count during a drag, so they may double as something else
    auto duringDrag = [](Action a) { return a == Action::DragRotate || a == Action::DragTilt; };
    Action taken = Action::Count;
    for (int i = 0; chord != 0 && i < kCount; ++i) {
        const Action other = static_cast<Action>(i);
        if (other != action && duringDrag(other) != duringDrag(action)) continue;
        for (ImGuiKeyChord& c : m_chords[static_cast<size_t>(i)]) {
            if (c != chord) continue;
            c = 0;
            if (other != action) taken = other;
        }
    }
    m_chords[static_cast<size_t>(action)][static_cast<size_t>(slot)] = chord;
    return taken;
}

// -----------------------------------------------------------------------------
// Text
// -----------------------------------------------------------------------------

std::string Keybinds::ChordToText(ImGuiKeyChord chord) {
    if (chord == 0) return "";
    std::string text;
    if (chord & ImGuiMod_Ctrl) text += "Ctrl+";
    if (chord & ImGuiMod_Shift) text += "Shift+";
    if (chord & ImGuiMod_Alt) text += "Alt+";
    if (chord & ImGuiMod_Super) text += "Super+";
    return text + ImGui::GetKeyName(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_));
}

ImGuiKeyChord Keybinds::ChordFromText(const std::string& text) {
    ImGuiKeyChord chord = 0;
    std::string rest = text;
    for (bool more = true; more;) {
        more = false;
        for (const auto& [name, mod] : {std::pair<const char*, int>{"Ctrl+", ImGuiMod_Ctrl}, {"Shift+", ImGuiMod_Shift}, {"Alt+", ImGuiMod_Alt}, {"Super+", ImGuiMod_Super}}) {
            if (rest.rfind(name, 0) != 0) continue;
            rest.erase(0, std::char_traits<char>::length(name));
            chord |= mod;
            more = true;
        }
    }
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
        const ImGuiKey key = static_cast<ImGuiKey>(k);
        if (IsKeyboardKey(key) && rest == ImGui::GetKeyName(key)) return chord | key;
    }
    return 0;
}

std::string Keybinds::Text(Action action) const {
    const Chords& c = Get(action);
    return ChordToText(c[0] != 0 ? c[0] : c[1]);
}

// -----------------------------------------------------------------------------
// Keys
// -----------------------------------------------------------------------------

bool Keybinds::SafeWhileTyping(ImGuiKeyChord chord) {
    const int key = chord & ~ImGuiMod_Mask_;
    return (chord & (ImGuiMod_Ctrl | ImGuiMod_Super)) != 0 || (key >= ImGuiKey_F1 && key <= ImGuiKey_F24);
}

bool Keybinds::IsPressed(Action action, bool typing) const {
    const ActionInfo& info = Info(action);
    if (typing && !info.whileTyping) return false;
    for (const ImGuiKeyChord chord : Get(action)) {
        if (chord == 0 || (typing && !SafeWhileTyping(chord)) || ImGui::GetIO().KeyMods != (chord & ImGuiMod_Mask_)) continue;
        if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_), info.repeats)) return true;
    }
    return false;
}

ImGuiKeyChord Keybinds::PressedChord() {
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
        const ImGuiKey key = static_cast<ImGuiKey>(k);
        if (IsKeyboardKey(key) && ImGui::IsKeyPressed(key, false)) return key | ImGui::GetIO().KeyMods;
    }
    return 0;
}

// -----------------------------------------------------------------------------
// File
// -----------------------------------------------------------------------------

bool Keybinds::Load(const std::filesystem::path& file) {
    ResetAll();
    std::string text;
    if (!ReadFile(file, text)) return true; // Never changed
    JsonValue root;
    JsonParser parser(text);
    const JsonValue* list = parser.Parse(root) ? root.Get("keybinds") : nullptr;
    if (!list || list->kind != JsonValue::Kind::Object) return false;
    for (size_t i = 0; i < m_chords.size(); ++i) {
        const JsonValue* keys = list->Get(kActions[i].id);
        if (!keys || keys->kind != JsonValue::Kind::Array) continue; // New in this version
        m_chords[i] = {};
        for (size_t slot = 0; slot < std::min<size_t>(keys->arr.size(), 2); ++slot) m_chords[i][slot] = ChordFromText(keys->arr[slot].AsStr(""));
    }
    return true;
}

bool Keybinds::Save(const std::filesystem::path& file) const {
    std::ostringstream os;
    os << "{\n  \"keybinds\": {";
    for (size_t i = 0; i < m_chords.size(); ++i) {
        os << (i ? ",\n    " : "\n    ") << JsonEscape(kActions[i].id) << ": [";
        bool first = true;
        for (const ImGuiKeyChord chord : m_chords[i]) {
            if (chord == 0) continue;
            os << (first ? "" : ", ") << JsonEscape(ChordToText(chord));
            first = false;
        }
        os << "]";
    }
    os << "\n  }\n}\n";
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    return WriteFileAtomic(file, os.str());
}

} // namespace velvet
