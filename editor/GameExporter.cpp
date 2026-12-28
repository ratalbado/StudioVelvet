#include "editor/GameExporter.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>

#include "engine/core/Paths.hpp"
#include "engine/project/Project.hpp"

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#endif

namespace fs = std::filesystem;

namespace velvet {

namespace {

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool IsFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

// Script text can hold any bytes. Text that is not valid UTF-8 cannot name a file, so it gives an empty path.
fs::path PathFromText(std::string_view text) {
    try {
        return PathFromUtf8(std::string(text));
    } catch (const std::system_error&) {
        return {};
    }
}

// True when `path` is `folder` or somewhere inside it. Both must be canonical.
bool IsInside(const fs::path& path, const fs::path& folder) {
    const std::string p = ToLower(PathToUtf8(path));
    std::string f = ToLower(PathToUtf8(folder));
    if (p == f) return true;
    if (f.empty() || f.back() != '/') f += '/';
    return p.compare(0, f.size(), f) == 0;
}

// Files that can name other files
bool IsTextAsset(const fs::path& path) {
    static const std::set<std::string> kExtensions = {
        ".rml", ".rcss", ".json", ".gltf", ".lua", ".luau", ".txt", ".csv", ".xml"
    };
    return kExtensions.contains(ToLower(PathToUtf8(path.extension())));
}

// Finds every file a scene needs, following references inside scripts, HUD documents,
// VFX presets and .gltf models. Key = path inside the export, value = file on disk.
class AssetCollector {
public:
    explicit AssetCollector(const fs::path& projectDir) : m_project(projectDir) {
        for (const char* folder : {"assets", "scripts"}) {
            std::error_code ec;
            fs::recursive_directory_iterator it(m_project / folder, fs::directory_options::skip_permission_denied, ec);
            for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (IsFile(it->path())) m_projectAssets.push_back(PathToUtf8(it->path().lexically_relative(m_project)));
            }
        }
    }

    const std::map<std::string, fs::path>& Files() const { return m_files; }
    const std::vector<std::string>& ProjectAssets() const { return m_projectAssets; }

    // The scene file has its own copy of the contents, so the game does not need this file
    void MarkEmbedded(const std::string& path) { m_embedded.insert(path); }
    bool IsUnused(const std::string& path) const { return !m_files.contains(path) && !m_embedded.contains(path); }
    std::vector<std::string> warnings;

    void AddProjectFile(const std::string& relative) { Add(relative, m_project / PathFromUtf8(relative)); }

    // A path typed into a property. Rewritten if the file lives outside the project,
    // because that location will not exist on another PC.
    void AddProperty(std::string& path, const std::string& owner) {
        if (path.empty() || IsBuiltInAsset(path)) return;
        const fs::path typed = PathFromUtf8(path);
        std::error_code ec;
        const fs::path source = fs::weakly_canonical(m_project / typed, ec); // An absolute `typed` replaces m_project
        if (ec || !IsFile(source)) {
            warnings.push_back("Missing file: " + path + " (used by " + owner + ")");
            return;
        }
        if (IsInside(source, m_project)) {
            const std::string relative = PathToUtf8(source.lexically_relative(m_project));
            if (typed.is_absolute() || path.find("..") != std::string::npos) path = relative;
            Add(relative, source);
            return;
        }
        std::string target;
        for (int i = 1; ; ++i) {
            const std::string folder = "assets/external" + (i == 1 ? std::string() : std::to_string(i)) + "/";
            target = folder + PathToUtf8(source.filename());
            const auto it = m_files.find(target);
            if (it == m_files.end() || it->second == source) break;
        }
        path = target;
        Add(target, source);
    }

    // Script text. Besides exact file names this understands paths that are built at runtime:
    // "assets/audio/step" .. i .. ".wav" pulls in every file starting with assets/audio/step.
    void AddScript(const std::string& source) {
        AddReferences(source, m_project, "");

        const std::string text = ToLower(source);
        for (const std::string& asset : m_projectAssets) { // VfxService:SpawnPreset("Name") needs neither folder nor extension
            const std::string low = ToLower(asset);
            if (!low.ends_with(".vfx.json")) continue;
            const size_t from = low.find_last_of('/') + 1;
            const std::string name = low.substr(from, low.size() - 9 - from);
            for (size_t pos = text.find(name); pos != std::string::npos; pos = text.find(name, pos + 1)) {
                const char before = pos > 0 ? text[pos - 1] : ' ', after = pos + name.size() < text.size() ? text[pos + name.size()] : ' ';
                const auto quote = [](char c) { return c == '"' || c == '\'' || c == '`' || c == '[' || c == ']'; };
                if ((quote(before) || before == '/') && quote(after)) { AddProjectFile(asset); break; }
            }
        }
        for (const std::string folder : {"assets", "scripts"}) {
            for (size_t pos = text.find(folder); pos != std::string::npos; pos = text.find(folder, pos + 1)) {
                const size_t end = std::min(text.find_first_of("\"'`]%{\r\n", pos), text.size());
                std::string prefix = text.substr(pos, end - pos);
                std::replace(prefix.begin(), prefix.end(), '\\', '/');
                prefix.erase(std::unique(prefix.begin(), prefix.end(), [](char a, char b) { return a == '/' && b == '/'; }), prefix.end());
                if (!prefix.starts_with(folder + "/") || IsFile(m_project / PathFromText(prefix))) continue;
                for (const std::string& asset : m_projectAssets) {
                    if (ToLower(asset).starts_with(prefix)) AddProjectFile(asset);
                }
            }
        }
    }

private:
    void Add(std::string target, const fs::path& source) {
        // Scripts may spell a path with different upper/lower case; use the real name so it is listed once
        std::error_code ec;
        const fs::path real = fs::canonical(source, ec);
        if (!ec && IsInside(real, m_project)) target = PathToUtf8(real.lexically_relative(m_project));
        if (!m_files.emplace(target, source).second || !IsTextAsset(source)) return;
        const std::string ext = ToLower(PathToUtf8(source.extension()));
        std::string text;
        ReadFile(source, text);
        if (ext == ".lua" || ext == ".luau") AddScript(text);
        else AddReferences(text, source.parent_path(), PathToUtf8(PathFromUtf8(target).parent_path()));
    }

    // Tries every quoted / delimited word as a file next to the document, then from the project folder.
    void AddReferences(const std::string& text, const fs::path& folder, const std::string& targetFolder) {
        auto tryWord = [&](std::string_view word) {
            while (!word.empty() && std::isspace(static_cast<unsigned char>(word.front()))) word.remove_prefix(1);
            while (!word.empty() && std::isspace(static_cast<unsigned char>(word.back())))  word.remove_suffix(1);
            if (word.size() < 3 || word.size() > 260 || word.find('.') == std::string_view::npos) return;
            const fs::path relative = PathFromText(word).lexically_normal();
            if (relative.empty() || relative.is_absolute() || relative.has_root_name()) return;

            if (const fs::path nearby = (folder / relative).lexically_normal(); IsFile(nearby)) {
                const std::string target = PathToUtf8((PathFromUtf8(targetFolder) / relative).lexically_normal());
                if (target.compare(0, 2, "..") != 0) { Add(target, nearby); return; }
            }
            if (*relative.begin() != ".." && IsFile(m_project / relative)) Add(PathToUtf8(relative), m_project / relative);
        };

        auto split = [](std::string_view s, const char* delimiters, auto&& each) {
            size_t start = 0;
            while (start <= s.size()) {
                const size_t end = std::min(s.find_first_of(delimiters, start), s.size());
                if (end > start) each(s.substr(start, end - start));
                start = end + 1;
            }
        };
        split(text, "\"'`<>()[]{};=\r\n", [&](std::string_view word) {
            if (word.size() > 1000) return; // Embedded data, not a path
            tryWord(word);
            split(word, " \t,:", tryWord);
        });
    }

    fs::path m_project;
    std::vector<std::string> m_projectAssets;
    std::map<std::string, fs::path> m_files;
    std::set<std::string> m_embedded;
};

void CollectSceneAssets(World& world, AssetCollector& assets) {
    auto& reg = world.Registry();
    for (entt::entity e : reg.view<InstanceComponent>()) {
        const std::string& owner = reg.get<InstanceComponent>(e).name;
        ForEachAssetPath(world, e, [&](std::string& path, AssetKind kind) {
            if (kind == AssetKind::VfxPreset) { assets.MarkEmbedded(path); return; }
            assets.AddProperty(path, owner);
        });
        if (auto* c = reg.try_get<ScriptComponent>(e); c && c->filePath.empty()) assets.AddScript(c->source);
    }
}

// Throws std::runtime_error with a user-facing message.
void CheckOutputFolder(const fs::path& output, const fs::path& project) {
    bool insideContent = false;
    for (const char* folder : {"assets", "scenes", "scripts", Project::kAutosaveFolder}) insideContent |= IsInside(output, project / folder);
    if (IsInside(project, output) || insideContent) {
        throw std::runtime_error("Pick a separate output folder, not the project folder itself or a folder with its content.");
    }
    std::error_code ec;
    if (!fs::exists(output, ec)) return;
    if (!fs::is_directory(output, ec)) throw std::runtime_error("The output path is a file, not a folder.");
    if (!fs::is_empty(output, ec) && !IsFile(output / GameManifest::kFileName)) {
        throw std::runtime_error("The output folder already has other files in it. Pick an empty or new folder.");
    }
}

} // namespace

std::string MakeSafeFileName(const std::string& name) {
    std::string out;
    for (char c : name) {
        const bool bad = static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos;
        out += bad ? '_' : c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    out.erase(0, std::min(out.find_first_not_of(' '), out.size()));
    if (out.size() > 100) { // Keep whole UTF-8 characters
        size_t cut = 100;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out.resize(cut);
    }

    // Windows device names cannot be file names, even with an extension
    const std::string stem = ToLower(out.substr(0, out.find('.')));
    const bool numbered = stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && std::isdigit(static_cast<unsigned char>(stem[3]));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || numbered) out = "_" + out;
    return out;
}

std::string FormatFileSize(std::uintmax_t bytes) {
    char buf[32];
    if (bytes < 1024 * 1024) std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    else std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

GameExportResult ExportGame(const World& scene, const SceneCamera& camera, const GameExportOptions& options) {
    GameExportResult result;
    try {
        const std::string fileName = MakeSafeFileName(options.manifest.gameName);
        if (fileName.empty()) throw std::runtime_error("Enter a game name.");
        if (options.outputDir.empty()) throw std::runtime_error("Enter an output folder.");
        if (!IsFile(options.playerExe)) {
            throw std::runtime_error("VelvetPlayer was not found next to StudioVelvet. Build it first: cmake --build build --config Release --target VelvetPlayer");
        }

        const fs::path project = fs::canonical(options.projectDir);
        const fs::path output  = fs::weakly_canonical(project / PathFromUtf8(options.outputDir));
        CheckOutputFolder(output, project);

        World world; // A copy, because paths outside the project get rewritten
        scene.CloneTo(world);
        AssetCollector assets(project);
        CollectSceneAssets(world, assets);
        std::vector<std::string> terrainFiles; // Written with the scene from what is loaded, never copied from the project
        for (const entt::entity e : world.Registry().view<TerrainComponent>()) {
            terrainFiles.push_back(TerrainFilePath(world, e, options.manifest.startupScene));
            assets.MarkEmbedded(terrainFiles.back());
        }
        if (IsFile(project / "assets/fonts/default.ttf")) assets.AddProjectFile("assets/fonts/default.ttf"); // Loaded by the HUD
        if (options.includeAllAssets) {
            for (const std::string& asset : assets.ProjectAssets()) assets.AddProjectFile(asset);
        }
        result.warnings = assets.warnings;

        auto pathKey = [](const fs::path& p) { return ToLower(PathToUtf8(p)); }; // One spelling per file
        std::set<std::string> written;
        auto prepare = [&](const fs::path& target) {
            fs::create_directories(target.parent_path());
            if (written.insert(pathKey(target)).second) ++result.fileCount;
            return target;
        };

        for (const auto& [target, source] : assets.Files()) {
            fs::copy_file(source, prepare(output / PathFromUtf8(target)), fs::copy_options::overwrite_existing);
        }
        prepare(output / PathFromUtf8(options.manifest.startupScene));
        for (const std::string& file : terrainFiles) fs::remove(prepare(output / PathFromUtf8(file)));
        if (!SaveSceneFile(options.manifest.startupScene, world, camera, PathToUtf8(output))) throw std::runtime_error("Could not write the scene file.");
        if (!SaveGameManifest(prepare(output / GameManifest::kFileName), options.manifest)) {
            throw std::runtime_error("Could not write game.manifest.json.");
        }
        result.gameExe = output / PathFromUtf8(fileName + PathToUtf8(options.playerExe.extension()));
        std::error_code ec;
        fs::copy_file(options.playerExe, prepare(result.gameExe), fs::copy_options::overwrite_existing, ec);
        if (ec) throw std::runtime_error("Could not write " + PathToUtf8(result.gameExe) + ". If the game is running, close it and export again.");

        std::string unused;
        int unusedCount = 0;
        for (const std::string& asset : assets.ProjectAssets()) {
            if (!assets.IsUnused(asset) || asset.ends_with(".scene.json")) continue;
            if (++unusedCount <= 8) unused += (unused.empty() ? "" : ", ") + asset;
        }
        if (unusedCount > 0) {
            result.warnings.push_back("Left out " + std::to_string(unusedCount) + " asset(s) the scene never mentions: " + unused +
                                      (unusedCount > 8 ? ", ..." : ""));
        }
        int leftovers = 0;
        for (const auto& entry : fs::recursive_directory_iterator(output)) {
            if (!entry.is_regular_file()) continue;
            if (written.contains(pathKey(entry.path()))) result.totalBytes += entry.file_size();
            else ++leftovers;
        }
        if (leftovers > 0) {
            result.warnings.push_back(std::to_string(leftovers) + " older file(s) from before are still in the output folder and not counted in the size.");
        }
        result.ok = true;
    } catch (const fs::filesystem_error& e) {
        result.error = "Could not write the export (" + e.code().message() + "): " + PathToUtf8(e.path1());
    } catch (const std::exception& e) {
        result.error = e.what();
    }
    return result;
}

bool LaunchExportedGame(const fs::path& gameExe) {
#ifdef _WIN32
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const std::wstring folder = gameExe.parent_path().wstring();
    if (!CreateProcessW(gameExe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &startup, &process)) return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    std::string quoted = "'";
    for (char c : gameExe.string()) quoted += (c == '\'') ? std::string("'\\''") : std::string(1, c);
    return std::system((quoted + "' &").c_str()) == 0;
#endif
}

} // namespace velvet
