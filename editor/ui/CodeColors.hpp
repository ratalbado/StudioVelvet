#pragma once

// Finds keywords, text, numbers and comments in code, to color them in the Script Editor.

#include <functional>
#include <string>
#include <string_view>

#include "editor/ui/ThemeManager.hpp"

namespace velvet {

enum class CodeLanguage { Luau, Shader, Markup, Style, Plain };
CodeLanguage LanguageOf(const std::string& path);

// Calls `token` for every piece of code in order, without gaps. A piece never contains a line break.
// Everything ordinary has ThemeColor::Text.
void ColorCode(std::string_view code, CodeLanguage language, const std::function<void(size_t begin, size_t end, ThemeColor color)>& token);

} // namespace velvet
