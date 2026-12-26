#include "engine/project/Project.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Paths.hpp"
#include "engine/core/Uuid.hpp"

namespace fs = std::filesystem;

namespace lego {

namespace {

constexpr const char* kStandardFolders[] = {
    "scenes", "scripts", "assets/models", "assets/textures", "assets/audio",
    "assets/ui", "assets/vfx", "assets/shaders", ".autosave"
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
       << "  \"Format\": \"lego-project\",\n"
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
       << "  \"Template\": " << JsonEscape(c.templateName) << "\n"
       << "}\n";
    return os.str();
}

bool ParseProjectConfig(const std::string& json, ProjectConfig& out, std::string& error) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root)) { error = "it is not valid JSON"; return false; }
    const JsonValue* format = root.Get("Format");
    if (!format || format->AsStr("") != "lego-project") { error = "it is not a Lego Studio project"; return false; }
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

    // The id also names a folder in the Team Create cache, so only accept the format we write
    const auto id = UuidFromString(c.projectId);
    c.projectId = UuidToString(id ? *id : GenerateUuid());
    if (c.name.empty()) c.name = "Untitled";
    c.defaultWindowWidth  = std::clamp(c.defaultWindowWidth, 320, 7680);
    c.defaultWindowHeight = std::clamp(c.defaultWindowHeight, 240, 4320);
    out = std::move(c);
    return true;
}

bool Project::Open(const fs::path& folderOrFile, std::string& error) {
    std::error_code ec;
    fs::path folder = folderOrFile;
    if (folder.filename() == kFileName) folder = folder.parent_path();
    folder = fs::canonical(folder, ec);
    if (ec) { error = "The folder does not exist: " + PathToUtf8(folderOrFile); return false; }

    std::ifstream in(folder / kFileName, std::ios::binary);
    if (!in) { error = "There is no project.lego.json in " + PathToUtf8(folder); return false; }
    std::ostringstream ss;
    ss << in.rdbuf();
    ProjectConfig loaded;
    std::string reason;
    if (!ParseProjectConfig(ss.str(), loaded, reason)) {
        error = "Could not read project.lego.json: " + reason + ".";
        return false;
    }
    config = std::move(loaded);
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
    return IsOpen() && WriteFileAtomic(m_root / kFileName, SerializeProjectConfig(config));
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
        {".rml", "assets/ui"}, {".rcss", "assets/ui"},
        {".vert", "assets/shaders"}, {".frag", "assets/shaders"}, {".glsl", "assets/shaders"},
        {".png", "assets/textures"}, {".jpg", "assets/textures"}, {".jpeg", "assets/textures"}, {".tga", "assets/textures"},
        {".ttf", "assets/fonts"}, {".otf", "assets/fonts"}
    };
    for (const auto& [extension, folder] : kFolders) if (name.ends_with(extension)) return folder;
    return "assets";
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
            visit(emitter.meshPath, AssetKind::Model);
            visit(emitter.shapeMeshPath, AssetKind::Model);
            visit(emitter.customFragPath, AssetKind::Shader);
        }
    }
}

} // namespace lego
