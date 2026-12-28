#pragma once

#include <string_view>

// Names from before the project was called StudioVelvet. Old projects, scenes and exported
// games still open. Nothing new is written with these names.
namespace velvet::legacy {

inline constexpr const char* kSettingsFolder = "LegoStudio";
inline constexpr const char* kProjectFile    = "project.lego.json";

// True for `current` ("velvet-scene") and for the old spelling of the same format.
inline bool IsFormat(std::string_view text, std::string_view current) {
    constexpr std::string_view now = "velvet-", old = "lego-";
    if (text == current) return true;
    return current.starts_with(now) && text.starts_with(old) && text.substr(old.size()) == current.substr(now.size());
}

} // namespace velvet::legacy
