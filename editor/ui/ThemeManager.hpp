#pragma once

// How Studio looks: colors, rounding, spacing and see-through panels. Six themes are built in; your
// own are .theme.json files in %APPDATA%/StudioVelvet/themes.

#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include <imgui.h>

namespace velvet {

// The theme and wallpaper menus are not finished: true shows them (Theme tab, two Settings tabs, palette)
inline constexpr bool kShowThemeMenus = false;

struct JsonValue;

enum class ThemeColor {
    Accent, Window, Panel, Header, Hover, Active, Field, Border, Text, TextDim,
    CodeKeyword, CodeString, CodeNumber, CodeComment, CodeFunction,
    Count
};

struct Theme {
    std::string name = "Studio Next-Gen Dark";
    std::array<ImVec4, static_cast<size_t>(ThemeColor::Count)> colors{};
    float windowRounding = 7.0f, frameRounding = 5.0f, panelPadding = 8.0f, borderThickness = 1.0f;
    float panelOpacity = 1.0f; // Below 1, wallpapers shine through

    ImVec4& operator[](ThemeColor c) { return colors[static_cast<size_t>(c)]; }
    const ImVec4& operator[](ThemeColor c) const { return colors[static_cast<size_t>(c)]; }
    bool IsLight() const;
};

class ThemeManager {
public:
    static constexpr float kMinOpacity = 0.55f;
    static const std::vector<Theme>& Presets();
    static const char* ColorId(ThemeColor color);    // In files
    static const char* ColorLabel(ThemeColor color); // On screen

    ThemeManager() : m_current(Presets().front()) {}

    Theme& Current() { return m_current; }
    const Theme& Current() const { return m_current; }
    void Use(const Theme& theme) { m_current = theme; }
    bool IsChanged() const; // Differs from the preset or saved theme of that name

    const std::vector<Theme>& Saved() const { return m_saved; }
    void LoadSaved(const std::filesystem::path& folder);
    bool SaveAs(const std::string& name, std::string& error); // Into the folder, and use it
    bool DeleteSaved(const std::string& name);

    static bool Load(const std::filesystem::path& file, Theme& theme, std::string& error);
    static bool Save(const std::filesystem::path& file, const Theme& theme);
    static std::string ToJson(const Theme& theme, const std::string& indent = "");
    static void FromJson(const JsonValue& json, Theme& theme); // Missing or bad values keep what `theme` has

    void Apply(ImGuiStyle& style, float scale) const;

private:
    Theme m_current;
    std::vector<Theme> m_saved;
    std::filesystem::path m_folder;
};

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t);
ImVec4 WithAlpha(ImVec4 color, float alpha);

} // namespace velvet
