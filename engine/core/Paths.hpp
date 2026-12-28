#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace velvet {

// Folder that holds the running .exe (independent of the current directory).
std::filesystem::path GetExecutableDir();

// ImGui, JSON and Luau strings are UTF-8, but std::filesystem on Windows treats
// a plain std::string as ANSI. Convert through these for any user-typed path.
std::filesystem::path PathFromUtf8(const std::string& utf8);
std::string PathToUtf8(const std::filesystem::path& path); // Always uses '/'

// Joins a relative path (from a scene, a script or a teammate) to `root`. Empty when the result
// would not be a file inside `root`: absolute paths, drive letters, "..", links that lead out.
std::optional<std::filesystem::path> ResolveInside(const std::filesystem::path& root, const std::string& relative);

bool ReadFile(const std::filesystem::path& path, std::string& out);
// Writes a temporary file first, so a crash or full disk cannot leave a half-written file behind.
// Renames, replacing `to`. Tries for up to half a second: on Windows this fails while another
// program, e.g. a virus scanner, has one of the files open.
bool RenameFile(const std::filesystem::path& from, const std::filesystem::path& to);
bool WriteFileAtomic(const std::filesystem::path& path, const std::string& data);

} // namespace velvet
