#include "editor/ui/ThemeManager.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Paths.hpp"
#include "editor/GameExporter.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr const char* kExtension = ".theme.json";

struct ColorName { const char* id; const char* label; };
constexpr ColorName kNames[] = { // In the order of the enum
    {"accent", "Accent"}, {"window", "Window background"}, {"panel", "Panel background"}, {"header", "Header"},
    {"hover", "Hover highlight"}, {"active", "Active highlight"}, {"field", "Input fields"}, {"border", "Borders"},
    {"text", "Text"}, {"textDim", "Dim text"},
    {"codeKeyword", "Keywords"}, {"codeString", "Text in quotes"}, {"codeNumber", "Numbers"}, {"codeComment", "Comments"}, {"codeFunction", "Functions"},
};
static_assert(std::size(kNames) == static_cast<size_t>(ThemeColor::Count));

ImVec4 Hex(unsigned rgb) { return {((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, 1.0f}; }

std::string ToHex(const ImVec4& c) {
    auto byte = [](float v) { return static_cast<unsigned>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    char text[16];
    if (c.w >= 0.999f) std::snprintf(text, sizeof(text), "#%02X%02X%02X", byte(c.x), byte(c.y), byte(c.z));
    else std::snprintf(text, sizeof(text), "#%02X%02X%02X%02X", byte(c.x), byte(c.y), byte(c.z), byte(c.w));
    return text;
}

bool FromHex(const std::string& text, ImVec4& color) {
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return false;
    const unsigned long value = std::strtoul(text.c_str() + 1, nullptr, 16);
    const bool alpha = text.size() == 9;
    color = Hex(static_cast<unsigned>(alpha ? value >> 8 : value));
    if (alpha) color.w = static_cast<float>(value & 255) / 255.0f;
    return true;
}

Theme Make(const char* name, std::array<unsigned, static_cast<size_t>(ThemeColor::Count)> colors, float windowRounding, float frameRounding, float border, float opacity) {
    Theme t;
    t.name = name;
    for (size_t i = 0; i < colors.size(); ++i) t.colors[i] = Hex(colors[i]);
    t.windowRounding = windowRounding;
    t.frameRounding = frameRounding;
    t.borderThickness = border;
    t.panelOpacity = opacity;
    return t;
}

} // namespace

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t}; }
ImVec4 WithAlpha(ImVec4 color, float alpha) { color.w = alpha; return color; }

bool Theme::IsLight() const {
    const ImVec4& c = (*this)[ThemeColor::Panel];
    return c.x * 0.30f + c.y * 0.59f + c.z * 0.11f > 0.5f;
}

const char* ThemeManager::ColorId(ThemeColor color) { return kNames[static_cast<size_t>(color)].id; }
const char* ThemeManager::ColorLabel(ThemeColor color) { return kNames[static_cast<size_t>(color)].label; }

const std::vector<Theme>& ThemeManager::Presets() {
    // Accent, window, panel, header, hover, active, field, border, text, dim | keyword, string, number, comment, function
    static const std::vector<Theme> presets = {
        Make("Studio Next-Gen Dark", {0x3D8BFF, 0x16181D, 0x1E2128, 0x272B34, 0x2F3644, 0x2A4A7C, 0x14161B, 0x343945, 0xE8EAF0, 0x8E95A5,
                                      0xC792EA, 0xA5D6A7, 0xF7B26A, 0x6B7689, 0x6CB6FF}, 7.0f, 5.0f, 1.0f, 1.0f),
        Make("Studio Clean Light",   {0x0A66E8, 0xE4E7ED, 0xFAFBFC, 0xEBEEF3, 0xDCE6F6, 0xBCD5FA, 0xFFFFFF, 0xCBD1DB, 0x1D2430, 0x667084,
                                      0x8B2FC9, 0x1B7F3B, 0xB35300, 0x7B8494, 0x0B5CC4}, 7.0f, 5.0f, 1.0f, 1.0f),
        Make("Midnight OLED",        {0x7C8CFF, 0x000000, 0x050507, 0x101016, 0x1B1C28, 0x2B2F5A, 0x0D0D12, 0x22232E, 0xECEDF5, 0x7F8293,
                                      0xB59BFF, 0x7FE0B0, 0xFFB86B, 0x6A6E84, 0x82AAFF}, 8.0f, 6.0f, 1.0f, 1.0f),
        Make("Sakura Glass",         {0xFF7EB0, 0x2A1A28, 0x352233, 0x46303F, 0x5C3B50, 0x86476A, 0x251724, 0x6A4559, 0xFFF1F6, 0xD0A6B8,
                                      0xFF9CC8, 0xB8E6B0, 0xFFC98A, 0x9A7488, 0xE0B3FF}, 12.0f, 9.0f, 1.0f, 0.74f),
        Make("Cyberpunk Neon",       {0x00F0FF, 0x0A0614, 0x120B22, 0x1E1038, 0x34165A, 0x7A0F78, 0x0C0718, 0x5A2BB0, 0xF2F0FF, 0x9A86C8,
                                      0xFF3DCB, 0xF9F871, 0xFF9F43, 0x6C5A99, 0x00F0FF}, 2.0f, 2.0f, 1.0f, 0.88f),
        Make("Warm Mocha",           {0xE8A15C, 0x1F1815, 0x2A211D, 0x382C26, 0x473830, 0x6B4A33, 0x1B1512, 0x4A3B33, 0xF5EBE1, 0xAE9A8B,
                                      0xE8A0A0, 0xB9CF9A, 0xF0C078, 0x86746A, 0xF0B98A}, 9.0f, 7.0f, 1.0f, 1.0f),
    };
    return presets;
}

bool ThemeManager::IsChanged() const {
    for (const auto* list : {&Presets(), &m_saved}) for (const Theme& t : *list) if (t.name == m_current.name) return ToJson(t) != ToJson(m_current);
    return true;
}

// -----------------------------------------------------------------------------
// Files
// -----------------------------------------------------------------------------

std::string ThemeManager::ToJson(const Theme& t, const std::string& indent) {
    std::ostringstream os;
    os << "{\n" << indent << "  \"name\": " << JsonEscape(t.name) << ",\n" << indent << "  \"colors\": {";
    for (size_t i = 0; i < t.colors.size(); ++i) os << (i ? ",\n" : "\n") << indent << "    \"" << kNames[i].id << "\": \"" << ToHex(t.colors[i]) << "\"";
    os << "\n" << indent << "  },\n"
       << indent << "  \"windowRounding\": " << JsonNumber(t.windowRounding) << ",\n" << indent << "  \"frameRounding\": " << JsonNumber(t.frameRounding) << ",\n"
       << indent << "  \"panelPadding\": " << JsonNumber(t.panelPadding) << ",\n" << indent << "  \"borderThickness\": " << JsonNumber(t.borderThickness) << ",\n"
       << indent << "  \"panelOpacity\": " << JsonNumber(t.panelOpacity) << "\n" << indent << "}";
    return os.str();
}

void ThemeManager::FromJson(const JsonValue& json, Theme& t) {
    if (const JsonValue* j = json.Get("name")) t.name = j->AsStr(t.name);
    if (const JsonValue* colors = json.Get("colors")) {
        for (size_t i = 0; i < t.colors.size(); ++i) if (const JsonValue* c = colors->Get(kNames[i].id)) FromHex(c->AsStr(""), t.colors[i]);
    }
    auto number = [&](const char* key, float& value, float low, float high) {
        if (const JsonValue* j = json.Get(key)) value = std::clamp(j->AsFloat(value), low, high);
    };
    number("windowRounding", t.windowRounding, 0.0f, 20.0f);
    number("frameRounding", t.frameRounding, 0.0f, 16.0f);
    number("panelPadding", t.panelPadding, 2.0f, 20.0f);
    number("borderThickness", t.borderThickness, 0.0f, 3.0f);
    number("panelOpacity", t.panelOpacity, kMinOpacity, 1.0f);
}

bool ThemeManager::Load(const fs::path& file, Theme& theme, std::string& error) {
    std::string text;
    if (!ReadFile(file, text)) { error = "Could not read the file."; return false; }
    JsonValue root;
    JsonParser parser(text);
    if (!parser.Parse(root) || !root.Get("colors")) { error = "This is not a theme file."; return false; }
    theme = Presets().front();
    theme.name = PathToUtf8(file.filename());
    if (theme.name.ends_with(kExtension)) theme.name.resize(theme.name.size() - std::string(kExtension).size());
    FromJson(root, theme);
    return true;
}

bool ThemeManager::Save(const fs::path& file, const Theme& theme) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    return WriteFileAtomic(file, ToJson(theme) + "\n");
}

void ThemeManager::LoadSaved(const fs::path& folder) {
    m_folder = folder;
    m_saved.clear();
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        Theme t;
        std::string error;
        if (PathToUtf8(it->path().filename()).ends_with(kExtension) && Load(it->path(), t, error)) m_saved.push_back(std::move(t));
    }
    std::sort(m_saved.begin(), m_saved.end(), [](const Theme& a, const Theme& b) { return a.name < b.name; });
}

bool ThemeManager::SaveAs(const std::string& name, std::string& error) {
    const std::string safe = MakeSafeFileName(name);
    if (safe.empty()) { error = "Enter a name."; return false; }
    for (const Theme& t : Presets()) if (t.name == name) { error = "That name belongs to a built-in theme."; return false; }
    Theme theme = m_current;
    theme.name = name;
    if (!Save(m_folder / PathFromUtf8(safe + kExtension), theme)) { error = "Could not save the theme."; return false; }
    m_current = theme;
    LoadSaved(m_folder);
    return true;
}

bool ThemeManager::DeleteSaved(const std::string& name) {
    std::error_code ec;
    for (fs::directory_iterator it(m_folder, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        Theme t;
        std::string error;
        if (!PathToUtf8(it->path().filename()).ends_with(kExtension) || !Load(it->path(), t, error) || t.name != name) continue;
        const bool ok = fs::remove(it->path(), ec);
        LoadSaved(m_folder);
        return ok;
    }
    return false;
}

// -----------------------------------------------------------------------------
// To ImGui
// -----------------------------------------------------------------------------

void ThemeManager::Apply(ImGuiStyle& s, float scale) const {
    const Theme& t = m_current;
    const float dpi = s.FontScaleDpi, fontScale = s.FontScaleMain, fontSize = s.FontSizeBase;
    s = ImGuiStyle();
    s.FontScaleDpi = dpi;
    s.FontScaleMain = fontScale;
    s.FontSizeBase = fontSize;

    const float pad = t.panelPadding;
    s.WindowPadding = {pad, pad};
    s.FramePadding = {std::max(pad * 0.9f, 4.0f), std::max(pad * 0.5f, 3.0f)};
    s.CellPadding = {6.0f, 3.0f};
    s.ItemSpacing = {std::max(pad * 0.85f, 4.0f), std::max(pad * 0.65f, 3.0f)};
    s.ItemInnerSpacing = {6.0f, 4.0f};
    s.IndentSpacing = 16.0f;
    s.ScrollbarSize = 12.0f;
    s.GrabMinSize = 10.0f;
    s.WindowRounding = s.ChildRounding = s.PopupRounding = t.windowRounding;
    s.FrameRounding = s.GrabRounding = t.frameRounding;
    s.TabRounding = std::min(t.frameRounding + 1.0f, 10.0f);
    s.ScrollbarRounding = 8.0f;
    s.WindowBorderSize = s.PopupBorderSize = s.ChildBorderSize = t.borderThickness;
    s.FrameBorderSize = 0.0f;
    s.TabBarBorderSize = 1.0f;
    s.TabBarOverlineSize = 2.0f;
    s.WindowTitleAlign = {0.0f, 0.5f};
    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.DockingSeparatorSize = 3.0f;
    s.SeparatorTextBorderSize = 1.0f;
    s.ScaleAllSizes(scale);

    const ImVec4 accent = t[ThemeColor::Accent], window = t[ThemeColor::Window], panel = t[ThemeColor::Panel], header = t[ThemeColor::Header];
    const ImVec4 hover = t[ThemeColor::Hover], active = t[ThemeColor::Active], field = t[ThemeColor::Field], border = t[ThemeColor::Border];
    const ImVec4 text = t[ThemeColor::Text], dim = t[ThemeColor::TextDim];
    const float o = std::clamp(t.panelOpacity, kMinOpacity, 1.0f), clear = o < 0.999f ? 0.80f : 1.0f; // Fields and headers, on top of a panel
    const ImVec4 none(0.0f, 0.0f, 0.0f, 0.0f);

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = text;
    c[ImGuiCol_TextDisabled] = dim;
    c[ImGuiCol_WindowBg] = WithAlpha(panel, o);
    c[ImGuiCol_ChildBg] = none;
    c[ImGuiCol_PopupBg] = WithAlpha(Mix(panel, window, 0.25f), std::max(o, 0.97f));
    c[ImGuiCol_Border] = border;
    c[ImGuiCol_BorderShadow] = none;
    c[ImGuiCol_FrameBg] = WithAlpha(field, clear);
    c[ImGuiCol_FrameBgHovered] = Mix(field, hover, 0.7f);
    c[ImGuiCol_FrameBgActive] = Mix(field, active, 0.6f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgCollapsed] = c[ImGuiCol_TitleBgActive] = WithAlpha(window, o);
    c[ImGuiCol_MenuBarBg] = WithAlpha(window, o);
    c[ImGuiCol_ScrollbarBg] = none;
    c[ImGuiCol_ScrollbarGrab] = WithAlpha(dim, 0.35f);
    c[ImGuiCol_ScrollbarGrabHovered] = WithAlpha(dim, 0.6f);
    c[ImGuiCol_ScrollbarGrabActive] = WithAlpha(accent, 0.8f);
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_CheckboxSelectedBg] = WithAlpha(Mix(field, accent, 0.25f), clear);
    c[ImGuiCol_SliderGrab] = WithAlpha(accent, 0.85f);
    c[ImGuiCol_SliderGrabActive] = accent;
    c[ImGuiCol_Button] = WithAlpha(Mix(header, text, 0.05f), clear);
    c[ImGuiCol_ButtonHovered] = Mix(hover, text, 0.05f);
    c[ImGuiCol_ButtonActive] = active;
    c[ImGuiCol_Header] = WithAlpha(header, clear);
    c[ImGuiCol_HeaderHovered] = hover;
    c[ImGuiCol_HeaderActive] = active;
    c[ImGuiCol_Separator] = border;
    c[ImGuiCol_SeparatorHovered] = WithAlpha(accent, 0.7f);
    c[ImGuiCol_SeparatorActive] = accent;
    c[ImGuiCol_ResizeGrip] = none;
    c[ImGuiCol_ResizeGripHovered] = WithAlpha(accent, 0.6f);
    c[ImGuiCol_ResizeGripActive] = accent;
    c[ImGuiCol_InputTextCursor] = accent;
    c[ImGuiCol_Tab] = none;
    c[ImGuiCol_TabHovered] = hover;
    c[ImGuiCol_TabSelected] = WithAlpha(panel, clear);
    c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = none;
    c[ImGuiCol_TabDimmedSelected] = WithAlpha(panel, clear);
    c[ImGuiCol_TabDimmedSelectedOverline] = WithAlpha(dim, 0.5f);
    c[ImGuiCol_DockingPreview] = WithAlpha(accent, 0.5f);
    c[ImGuiCol_DockingEmptyBg] = window;
    c[ImGuiCol_PlotLines] = c[ImGuiCol_PlotHistogram] = accent;
    c[ImGuiCol_PlotLinesHovered] = c[ImGuiCol_PlotHistogramHovered] = Mix(accent, text, 0.3f);
    c[ImGuiCol_TableHeaderBg] = header;
    c[ImGuiCol_TableBorderStrong] = border;
    c[ImGuiCol_TableBorderLight] = WithAlpha(border, 0.6f);
    c[ImGuiCol_TableRowBg] = none;
    c[ImGuiCol_TableRowBgAlt] = WithAlpha(text, 0.03f);
    c[ImGuiCol_TextLink] = accent;
    c[ImGuiCol_TextSelectedBg] = WithAlpha(accent, 0.35f);
    c[ImGuiCol_TreeLines] = WithAlpha(border, 0.8f);
    c[ImGuiCol_DragDropTarget] = accent;
    c[ImGuiCol_DragDropTargetBg] = WithAlpha(accent, 0.12f);
    c[ImGuiCol_NavCursor] = WithAlpha(accent, 0.8f);
    c[ImGuiCol_NavWindowingHighlight] = WithAlpha(text, 0.7f);
    c[ImGuiCol_NavWindowingDimBg] = c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.45f);
}

} // namespace velvet
