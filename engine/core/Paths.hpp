#pragma once

#include <filesystem>
#include <string>

namespace lego {

// Folder that holds the running .exe (independent of the current directory).
std::filesystem::path GetExecutableDir();

// ImGui, JSON and Luau strings are UTF-8, but std::filesystem on Windows treats
// a plain std::string as ANSI. Convert through these for any user-typed path.
std::filesystem::path PathFromUtf8(const std::string& utf8);
std::string PathToUtf8(const std::filesystem::path& path); // Always uses '/'

} // namespace lego
