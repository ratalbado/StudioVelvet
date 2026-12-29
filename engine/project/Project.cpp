#include "engine/project/Project.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Legacy.hpp"
#include "engine/core/Paths.hpp"
#include "engine/core/Uuid.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr const char* kStandardFolders[] = {
    "scenes", "scripts", "assets/models", "assets/textures", "assets/audio",
    "assets/ui", "assets/vfx", "assets/shaders", "assets/terrain", ".autosave"
};

void CreateStandardFolders(const fs::path& root) {
    std::error_code ec;
    for (const char* folder : kStandardFolders) fs::create_directories(root / folder, ec);
}

} // namespace

std::string UtcTimestamp() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buf;
}

std::string SerializeProjectConfig(const ProjectConfig& c) {
    std::ostringstream os;
    os << "{\n"
       << "  \"Format\": \"velvet-project\",\n"
       << "  \"Version\": 1,\n"
       << "  \"Name\": " << JsonEscape(c.name) << ",\n"
       << "  \"ProjectId\": " << JsonEscape(c.projectId) << ",\n"
       << "  \"EngineVersion\": " << JsonEscape(c.engineVersion) << ",\n"
       << "  \"StartupScene\": " << JsonEscape(c.startupScene) << ",\n"
       << "  \"DefaultWindowWidth\": " << c.defaultWindowWidth << ",\n"
       << "  \"DefaultWindowHeight\": " << c.defaultWindowHeight << ",\n"
       << "  \"DefaultQuality\": \"" << GraphicsQualityToString(c.defaultQuality) << "\",\n"
       << "  \"CreatedAt\": " << JsonEscape(c.createdAt) << ",\n"
       << "  \"LastOpened\": " << JsonEscape(c.lastOpened) << ",\n"
       << "  \"Template\": " << JsonEscape(c.templateName);
    if (!c.cloudRepo.empty()) {
        os << ",\n"
           << "  \"CloudRepo\": " << JsonEscape(c.cloudRepo) << ",\n"
           << "  \"CloudRoomCode\": " << JsonEscape(c.cloudRoomCode) << ",\n"
           << "  \"CloudBranch\": " << JsonEscape(c.cloudBranch.empty() ? std::string("main") : c.cloudBranch);
    }
    os << "\n}\n";
    return os.str();
}

bool ParseProjectConfig(const std::string& json, ProjectConfig& out, std::string& error) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root)) { error = "it is not valid JSON"; return false; }
    const JsonValue* format = root.Get("Format");
    if (!format || !legacy::IsFormat(format->AsStr(""), "velvet-project")) { error = "it is not a StudioVelvet project"; return false; }
    const JsonValue* version = root.Get("Version");
    if (!version || version->AsInt(0) != 1) { error = "it was made by a newer version of the engine"; return false; }

    ProjectConfig c;
    auto text = [&](const char* key, std::string& value) { if (auto* j = root.Get(key)) value = j->AsStr(value); };
    auto number = [&](const char* key, int& value) { if (auto* j = root.Get(key)) value = j->AsInt(value); };
    text("Name", c.name);
    text("ProjectId", c.projectId);
    text("EngineVersion", c.engineVersion);
    text("StartupScene", c.startupScene);
    number("DefaultWindowWidth", c.defaultWindowWidth);
    number("DefaultWindowHeight", c.defaultWindowHeight);
    std::string quality;
    text("DefaultQuality", quality);
    ParseGraphicsQuality(quality, c.defaultQuality);
    text("CreatedAt", c.createdAt);
    text("LastOpened", c.lastOpened);
    text("Template", c.templateName);
    text("CloudRepo", c.cloudRepo);
    text("CloudRoomCode", c.cloudRoomCode);
    text("CloudBranch", c.cloudBranch);
    if (c.cloudBranch.empty()) c.cloudBranch = "main";

    // The id also names a folder in the Team Create cache, so only accept the format we write
    const auto id = UuidFromString(c.projectId);
    c.projectId = UuidToString(id ? *id : GenerateUuid());
    if (c.name.empty()) c.name = "Untitled";
    c.defaultWindowWidth  = std::clamp(c.defaultWindowWidth, 320, 7680);
    c.defaultWindowHeight = std::clamp(c.defaultWindowHeight, 240, 4320);
    out = std::move(c);
    return true;
}

std::string Project::FileNameIn(const fs::path& folder) {
    std::error_code ec;
    if (fs::exists(folder / kFileName, ec)) return kFileName;
    if (fs::exists(folder / legacy::kProjectFile, ec)) return legacy::kProjectFile;
    return {};
}

bool Project::Open(const fs::path& folderOrFile, std::string& error) {
    std::error_code ec;
    fs::path folder = folderOrFile;
    if (folder.filename() == kFileName || folder.filename() == legacy::kProjectFile) folder = folder.parent_path();
    folder = fs::canonical(folder, ec);
    if (ec) { error = "The folder does not exist: " + PathToUtf8(folderOrFile); return false; }

    const std::string fileName = FileNameIn(folder);
    std::ifstream in(folder / (fileName.empty() ? kFileName : fileName), std::ios::binary);
    if (!in) { error = "There is no project.velvet.json in " + PathToUtf8(folder); return false; }
    std::ostringstream ss;
    ss << in.rdbuf();
    ProjectConfig loaded;
    std::string reason;
    if (!ParseProjectConfig(ss.str(), loaded, reason)) {
        error = "Could not read " + fileName + ": " + reason + ".";
        return false;
    }
    config = std::move(loaded);
    m_fileName = fileName;
    m_root = folder;
    CreateStandardFolders(m_root);
    return true;
}

bool Project::Create(const fs::path& folder, ProjectConfig newConfig, std::string& error) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path root = fs::canonical(folder, ec);
    if (ec) { error = "Could not create the folder " + PathToUtf8(folder) + "."; return false; }

    if (newConfig.projectId.empty()) newConfig.projectId = UuidToString(GenerateUuid());
    if (newConfig.createdAt.empty()) newConfig.createdAt = UtcTimestamp();
    if (newConfig.lastOpened.empty()) newConfig.lastOpened = newConfig.createdAt;
    m_root = root;
    m_fileName = kFileName;
    config = std::move(newConfig);
    CreateStandardFolders(m_root);
    if (!Save()) {
        error = "Could not write to " + PathToUtf8(root) + ".";
        Close();
        return false;
    }
    return true;
}

bool Project::Save() const {
    return IsOpen() && WriteFileAtomic(m_root / m_fileName, SerializeProjectConfig(config));
}

std::optional<fs::path> Project::ResolvePath(const std::string& relPath) const {
    if (!IsOpen()) return std::nullopt;
    return ResolveInside(m_root, relPath);
}

std::optional<std::string> Project::MakeRelative(const fs::path& path) const {
    if (!IsOpen() || path.empty()) return std::nullopt;
    std::error_code ec;
    const fs::path full = fs::weakly_canonical(m_root / path, ec); // An absolute `path` replaces m_root
    if (ec) return std::nullopt;
    const std::string relative = PathToUtf8(full.lexically_relative(m_root));
    if (relative == "." || !ResolveInside(m_root, relative)) return std::nullopt;
    return relative;
}

std::vector<std::string> Project::ListScenes() const {
    std::vector<std::string> scenes;
    for (const char* folder : {kSceneFolder, "assets/scenes"}) { // assets/scenes: used before projects existed
        std::error_code ec;
        fs::recursive_directory_iterator it(m_root / folder, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            const std::string path = PathToUtf8(it->path().lexically_relative(m_root));
            if (path.ends_with(kSceneExtension)) scenes.push_back(path);
        }
    }
    std::sort(scenes.begin(), scenes.end());
    return scenes;
}

const char* AssetFolder(AssetKind kind) {
    switch (kind) {
        case AssetKind::Shader:    return "assets/shaders";
        case AssetKind::Model:     return "assets/models";
        case AssetKind::Audio:     return "assets/audio";
        case AssetKind::Ui:        return "assets/ui";
        case AssetKind::Script:    return "scripts";
        case AssetKind::Texture:   return "assets/textures";
        case AssetKind::VfxPreset: return "assets/vfx";
    }
    return "assets";
}

std::string AssetFolderForFile(const fs::path& file) {
    std::string name = PathToUtf8(file.filename());
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    static const std::pair<const char*, const char*> kFolders[] = {
        {".scene.json", "scenes"}, {".vfx.json", "assets/vfx"}, {".lua", "scripts"}, {".luau", "scripts"},
        {".glb", "assets/models"}, {".gltf", "assets/models"}, {".bin", "assets/models"},
        {".wav", "assets/audio"}, {".mp3", "assets/audio"}, {".flac", "assets/audio"}, {".ogg", "assets/audio"},
        {".rml", "assets/ui"}, {".rcss", "assets/ui"}, {".terrain", "assets/terrain"},
        {".vert", "assets/shaders"}, {".frag", "assets/shaders"}, {".glsl", "assets/shaders"},
        {".png", "assets/textures"}, {".jpg", "assets/textures"}, {".jpeg", "assets/textures"}, {".tga", "assets/textures"},
        {".ttf", "assets/fonts"}, {".otf", "assets/fonts"}
    };
    for (const auto& [extension, folder] : kFolders) if (name.ends_with(extension)) return folder;
    return "assets";
}

namespace {

std::string ToLowerStr(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const std::vector<const char*>& ExtensionsForKind(AssetKind kind) {
    static const std::vector<const char*> kShader  = {".vert", ".frag", ".glsl"};
    static const std::vector<const char*> kModel   = {".glb", ".gltf"};
    static const std::vector<const char*> kAudio   = {".wav", ".mp3", ".ogg", ".flac"};
    static const std::vector<const char*> kUi      = {".rml"};
    static const std::vector<const char*> kScript  = {".lua", ".luau"};
    static const std::vector<const char*> kTexture = {".png", ".jpg", ".jpeg", ".tga", ".bmp"};
    static const std::vector<const char*> kVfx     = {".vfx.json"};
    switch (kind) {
        case AssetKind::Shader:    return kShader;
        case AssetKind::Model:     return kModel;
        case AssetKind::Audio:     return kAudio;
        case AssetKind::Ui:        return kUi;
        case AssetKind::Script:    return kScript;
        case AssetKind::Texture:   return kTexture;
        case AssetKind::VfxPreset: return kVfx;
    }
    return kAudio;
}

bool MatchesKindExtension(const std::string& lowerName, AssetKind kind) {
    for (const char* ext : ExtensionsForKind(kind)) {
        if (lowerName.ends_with(ext)) return true;
    }
    return false;
}

std::string StripAssetExtension(const std::string& filename) {
    const std::string low = ToLowerStr(filename);
    if (low.ends_with(".vfx.json"))   return filename.substr(0, filename.size() - 9);
    if (low.ends_with(".scene.json")) return filename.substr(0, filename.size() - 11);
    const size_t dot = filename.rfind('.');
    return (dot != std::string::npos && dot > 0) ? filename.substr(0, dot) : filename;
}

} // namespace

std::string AssetDisplayName(const std::string& path) {
    if (path.empty()) return "None";
    if (path == "__procedural_hero__") return "Built-in Hero";
    if (const VfxBuiltinPreset* preset = FindVfxBuiltinPreset(path)) return std::string("Built-in ") + preset->name;
    const std::string file = PathToUtf8(PathFromUtf8(path).filename());
    return StripAssetExtension(file);
}

std::string ResolveAssetPath(const std::string& nameOrPath, AssetKind kind) {
    if (nameOrPath.empty() || IsBuiltInAsset(nameOrPath)) return nameOrPath;
    if (kind == AssetKind::VfxPreset && (nameOrPath == "AnimeSlash" || nameOrPath == "ImpactExplosion")) {
        return nameOrPath;
    }

    std::error_code ec;
    const fs::path direct = PathFromUtf8(nameOrPath);
    if (fs::is_regular_file(direct, ec)) return nameOrPath;

    const fs::path cwd = fs::current_path(ec);
    if (ec) return nameOrPath;

    const fs::path kindDir = cwd / AssetFolder(kind);
    const auto& exts = ExtensionsForKind(kind);

    // 1. Direct lookup inside AssetFolder(kind) with or without extension (e.g. "anime_slash" -> "assets/audio/anime_slash.wav")
    if (fs::is_regular_file(kindDir / direct, ec)) {
        return PathToUtf8((fs::path(AssetFolder(kind)) / direct).lexically_normal());
    }
    for (const char* ext : exts) {
        const fs::path candidate = kindDir / PathFromUtf8(nameOrPath + ext);
        if (fs::is_regular_file(candidate, ec)) {
            return PathToUtf8((fs::path(AssetFolder(kind)) / PathFromUtf8(nameOrPath + ext)).lexically_normal());
        }
    }

    // 2. Recursive case-insensitive filename or stem match inside AssetFolder(kind), then assets/
    const std::string needle = ToLowerStr(StripAssetExtension(PathToUtf8(direct.filename())));
    const std::string needleFile = ToLowerStr(PathToUtf8(direct.filename()));
    const fs::path searchDirs[] = { kindDir, cwd / "assets" };
    for (const fs::path& dir : searchDirs) {
        if (!fs::is_directory(dir, ec)) continue;
        fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code entryEc;
            if (!it->is_regular_file(entryEc)) continue;
            const std::string fname = PathToUtf8(it->path().filename());
            const std::string lowerFname = ToLowerStr(fname);
            if (!MatchesKindExtension(lowerFname, kind)) continue;
            if (lowerFname == needleFile || ToLowerStr(StripAssetExtension(fname)) == needle) {
                std::string rel = PathToUtf8(it->path().lexically_relative(cwd));
                std::replace(rel.begin(), rel.end(), '\\', '/');
                return rel;
            }
        }
    }

    return nameOrPath;
}

std::vector<std::string> ListProjectAssets(const fs::path& projectRoot, AssetKind kind) {
    std::vector<std::string> results;
    if (projectRoot.empty()) return results;
    std::error_code ec;
    const fs::path searchDirs[] = { projectRoot / AssetFolder(kind), projectRoot / "assets" };
    for (size_t i = 0; i < 2; ++i) {
        if (i == 1 && kind == AssetKind::Script) break;
        const fs::path& dir = searchDirs[i];
        if (!fs::is_directory(dir, ec)) continue;
        fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code entryEc;
            if (!it->is_regular_file(entryEc)) continue;
            const std::string fname = PathToUtf8(it->path().filename());
            if (!MatchesKindExtension(ToLowerStr(fname), kind)) continue;
            std::string rel = PathToUtf8(it->path().lexically_relative(projectRoot));
            std::replace(rel.begin(), rel.end(), '\\', '/');
            if (std::find(results.begin(), results.end(), rel) == results.end()) {
                results.push_back(std::move(rel));
            }
        }
    }
    std::sort(results.begin(), results.end(), [](const std::string& a, const std::string& b) {
        return ToLowerStr(AssetDisplayName(a)) < ToLowerStr(AssetDisplayName(b));
    });
    return results;
}

void ForEachAssetPath(World& world, entt::entity e, const AssetPathVisitor& visit) {
    auto& reg = world.Registry();
    if (auto* c = reg.try_get<PartComponent>(e)) {
        visit(c->customVertPath, AssetKind::Shader);
        visit(c->customFragPath, AssetKind::Shader);
    }
    if (auto* c = reg.try_get<LightingComponent>(e))  visit(c->skyboxTexture, AssetKind::Texture);
    if (auto* c = reg.try_get<MeshPartComponent>(e))  visit(c->meshPath, AssetKind::Model);
    if (auto* c = reg.try_get<SoundComponent>(e))     visit(c->audioPath, AssetKind::Audio);
    if (auto* c = reg.try_get<ScreenGuiComponent>(e)) visit(c->documentPath, AssetKind::Ui);
    if (auto* c = reg.try_get<ScriptComponent>(e))    visit(c->filePath, AssetKind::Script);
    if (auto* c = reg.try_get<VfxSystemComponent>(e)) {
        visit(c->presetPath, AssetKind::VfxPreset);
        for (auto& emitter : c->emitters) {
            visit(emitter.texturePath, AssetKind::Texture);
            visit(emitter.noiseTexPath, AssetKind::Texture);
            visit(emitter.distortionTexPath, AssetKind::Texture);
            visit(emitter.rampTexPath, AssetKind::Texture);
            visit(emitter.meshPath, AssetKind::Model);
            visit(emitter.shapeMeshPath, AssetKind::Model);
            visit(emitter.customFragPath, AssetKind::Shader);
        }
    }
}

} // namespace velvet
