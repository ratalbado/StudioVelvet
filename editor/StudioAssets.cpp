// StudioApp: the Asset Browser, importing files, and editing text files of the project.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cctype>

#include <imgui_stdlib.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace fs = std::filesystem;

namespace lego {

namespace {

constexpr std::uintmax_t kMaxTextFile = 4u * 1024u * 1024u;

enum class FileType { Folder, Scene, Script, Ui, Shader, Text, VfxPreset, Model, Audio, Image, Other };

std::string LowerName(const std::string& path) {
    std::string s = path;
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

FileType GetFileType(const std::string& path) {
    const std::string s = LowerName(path);
    auto is = [&](std::initializer_list<const char*> extensions) {
        return std::any_of(extensions.begin(), extensions.end(), [&](const char* e) { return s.ends_with(e); });
    };
    if (is({Project::kSceneExtension})) return FileType::Scene;
    if (is({".vfx.json"})) return FileType::VfxPreset;
    if (is({".lua", ".luau"})) return FileType::Script;
    if (is({".rml", ".rcss"})) return FileType::Ui;
    if (is({".vert", ".frag", ".glsl"})) return FileType::Shader;
    if (is({".txt", ".md", ".json", ".csv", ".xml"})) return FileType::Text;
    if (is({".glb", ".gltf"})) return FileType::Model;
    if (is({".wav", ".mp3", ".flac", ".ogg"})) return FileType::Audio;
    if (is({".png", ".jpg", ".jpeg", ".tga", ".bmp"})) return FileType::Image;
    return FileType::Other;
}

struct FileBadge { const char* text; ImVec4 color; };
FileBadge GetBadge(FileType type) {
    switch (type) {
        case FileType::Folder:    return {"[Dir]", {0.92f, 0.78f, 0.42f, 1}};
        case FileType::Scene:     return {"[Scene]", {0.45f, 0.85f, 0.55f, 1}};
        case FileType::Script:    return {"[Lua]", {0.75f, 0.58f, 0.98f, 1}};
        case FileType::Ui:        return {"[UI]", {0.98f, 0.72f, 0.90f, 1}};
        case FileType::Shader:    return {"[GLSL]", {0.45f, 0.80f, 0.95f, 1}};
        case FileType::VfxPreset: return {"[VFX]", {1.00f, 0.58f, 0.22f, 1}};
        case FileType::Model:     return {"[Mesh]", {0.35f, 0.92f, 0.82f, 1}};
        case FileType::Audio:     return {"[Snd]", {0.58f, 0.96f, 0.62f, 1}};
        case FileType::Image:     return {"[Img]", {0.95f, 0.82f, 0.35f, 1}};
        case FileType::Text:
        case FileType::Other:     break;
    }
    return {"[File]", {0.70f, 0.74f, 0.80f, 1}};
}

bool IsEditableText(FileType type) {
    return type == FileType::Script || type == FileType::Ui || type == FileType::Shader ||
           type == FileType::Text || type == FileType::VfxPreset;
}

std::string JoinPath(const std::string& folder, const std::string& name) { return folder.empty() ? name : folder + "/" + name; }

// "stone.png" -> "stone (2).png" while the name is taken. Keeps double extensions like ".vfx.json".
std::string FreeName(const fs::path& folder, const std::string& name) {
    std::error_code ec;
    const size_t dot = name.find('.', 1);
    const std::string stem = name.substr(0, dot), extension = dot == std::string::npos ? "" : name.substr(dot);
    std::string result = name;
    for (int i = 2; fs::exists(folder / PathFromUtf8(result), ec); ++i) result = stem + " (" + std::to_string(i) + ")" + extension;
    return result;
}

} // namespace

// -----------------------------------------------------------------------------
// Text files
// -----------------------------------------------------------------------------

int StudioApp::LoadTextFile(const std::string& path) {
    for (size_t i = 0; i < m_openFiles.size(); ++i) if (m_openFiles[i].path == path) return static_cast<int>(i);
    const auto full = m_project.ResolvePath(path);
    std::error_code ec;
    std::string text;
    if (!full || !fs::is_regular_file(*full, ec)) { Logger::Error("File not found in the project: " + path); return -1; }
    if (fs::file_size(*full, ec) > kMaxTextFile) { Logger::Error("Too large to edit here: " + path); return -1; }
    if (!ReadFile(*full, text)) { Logger::Error("Could not read " + path); return -1; }
    if (text.find('\0') != std::string::npos) { Logger::Error("Not a text file: " + path); return -1; }
    m_openFiles.push_back(OpenTextFile{path, text, text});
    return static_cast<int>(m_openFiles.size()) - 1;
}

bool StudioApp::SaveTextFile(OpenTextFile& file) {
    if (file.text == file.saved) return true;
    if (const CollabUser* user = FileLockedByTeammate(file.path)) {
        Logger::Warn("Not saved: " + user->name + " is editing " + file.path + ".");
        return false;
    }
    const auto full = m_project.ResolvePath(file.path);
    if (!full || !WriteFileAtomic(*full, file.text)) { Logger::Error("Could not save " + file.path); return false; }
    file.saved = file.text;
    Logger::Info("Saved " + file.path);
    m_collab.FilesChanged();
    OnAssetChanged(file.path);
    return true;
}

bool StudioApp::SaveAllFiles() {
    bool ok = true;
    for (OpenTextFile& f : m_openFiles) ok &= SaveTextFile(f);
    return ok;
}

// A project file got new contents: from the editor here, an import, or a teammate.
void StudioApp::OnAssetChanged(const std::string& path) {
    m_assetRefreshTime = 0.0;
    switch (GetFileType(path)) {
        case FileType::Model:  m_anim.ReloadMesh(path); m_vfx.ReloadAsset(path); break;
        case FileType::Image:  m_vfx.ReloadAsset(path); m_ui.ReloadAll(ActiveWorld()); break;
        case FileType::Ui:     m_ui.ReloadAll(ActiveWorld()); break;
        case FileType::Shader: m_renderer.ReloadShaders(); m_vfx.ReloadShaders(); break;
        default: break;
    }
    for (OpenTextFile& f : m_openFiles) {
        if (f.path != path) continue;
        std::string text;
        const auto full = m_project.ResolvePath(path);
        if (!full || !ReadFile(*full, text) || text == f.saved) continue;
        if (f.text != f.saved) Logger::Warn(path + " changed on disk while you have unsaved edits to it. Saving will replace that version.");
        else f.text = text;
        f.saved = text;
    }
}

// Paths typed or pasted into Properties: "C:\...\MyGame\assets\a.wav" becomes "assets/a.wav", and a
// file from elsewhere is copied into the project. Teammates and exported games then have it too.
void StudioApp::MakeAssetPathsRelative(World& world, entt::entity entity) {
    if (!world.IsValid(entity) || !m_project.IsOpen()) return;
    ForEachAssetPath(world, entity, [&](std::string& path, AssetKind kind) {
        if (path.empty() || IsBuiltInAsset(path) || path == "AnimeSlash" || path == "ImpactExplosion") return;
        if (path.size() > 2 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2); // "Copy as path"
        const fs::path typed = PathFromUtf8(path);
        if (!typed.is_absolute() && m_project.ResolvePath(path)) {
            std::replace(path.begin(), path.end(), '\\', '/');
            return;
        }
        if (const auto relative = m_project.MakeRelative(typed)) { path = *relative; return; }
        std::error_code ec;
        const fs::path source = m_project.Root() / typed;
        if (!fs::is_regular_file(source, ec)) {
            Logger::Error("Not a file inside the project: " + path);
            return;
        }
        const std::string imported = ImportFile(source, AssetFolder(kind));
        if (!imported.empty()) path = imported;
    });
}

// -----------------------------------------------------------------------------
// Importing and creating
// -----------------------------------------------------------------------------

std::string StudioApp::ImportFile(const fs::path& source, const std::string& folder) {
    std::error_code ec;
    if (!fs::is_regular_file(source, ec)) { Logger::Warn("Only files can be imported: " + PathToUtf8(source)); return ""; }
    const auto target = m_project.ResolvePath(folder);
    if (!target) return "";
    fs::create_directories(*target, ec);
    const std::string path = folder + "/" + FreeName(*target, MakeSafeFileName(PathToUtf8(source.filename())));
    const auto full = m_project.ResolvePath(path);
    if (!full || !fs::copy_file(source, *full, ec)) {
        Logger::Error("Could not import " + PathToUtf8(source) + (ec ? ": " + ec.message() : std::string()));
        return "";
    }
    Logger::Info("Imported " + path);
    m_collab.FilesChanged();
    if (LowerName(path).ends_with(".gltf")) Logger::Warn("A .gltf often needs a .bin and textures next to it. A .glb has everything in one file.");
    OnAssetChanged(path);
    return path;
}

void StudioApp::ImportFiles(const std::vector<fs::path>& files) {
    if (!m_project.IsOpen()) return;
    for (const fs::path& file : files) {
        const std::string usual = AssetFolderForFile(file);
        const bool here = m_assetFolder == usual || m_assetFolder.starts_with(usual + "/");
        if (!ImportFile(file, here ? m_assetFolder : usual).empty() && !here) m_assetFolder = usual;
    }
}

void StudioApp::OpenAsset(const std::string& path) {
    const FileType type = GetFileType(path);
    if (type == FileType::Scene) {
        OpenSceneGuarded(path);
    } else if (IsEditableText(type)) {
        const int index = LoadTextFile(path);
        if (index >= 0) { m_activeFile = index; m_focusScriptEditor = true; }
    } else {
        Logger::Info("To use " + path + ", right-click it and choose Insert into Scene.");
    }
}

void StudioApp::InsertAsset(const std::string& path) {
    World& w = ActiveWorld();
    ClassType cls = ClassType::Script;
    switch (GetFileType(path)) {
        case FileType::Script:    cls = ClassType::Script; break;
        case FileType::Ui:        cls = ClassType::ScreenGui; break;
        case FileType::VfxPreset: cls = ClassType::VfxSystem; break;
        case FileType::Model:     cls = ClassType::MeshPart; break;
        case FileType::Audio:     cls = ClassType::Sound; break;
        default: return;
    }
    if (cls == ClassType::VfxSystem) {
        VfxSystemComponent preset;
        if (!LoadVfxPresetFile(path, preset)) return;
        InsertEntity(cls, m_selected);
        if (auto* c = w.Registry().try_get<VfxSystemComponent>(m_selected)) *c = std::move(preset);
    } else {
        InsertEntity(cls, m_selected);
    }
    if (!w.IsValid(m_selected)) return;
    auto& reg = w.Registry();
    std::string name = PathToUtf8(PathFromUtf8(path).filename());
    reg.get<InstanceComponent>(m_selected).name = name.substr(0, name.find('.', 1));
    if (auto* c = reg.try_get<ScriptComponent>(m_selected)) { c->filePath = path; c->source.clear(); }
    if (auto* c = reg.try_get<ScreenGuiComponent>(m_selected)) c->documentPath = path;
    if (auto* c = reg.try_get<SoundComponent>(m_selected)) c->audioPath = path;
    if (auto* c = reg.try_get<MeshPartComponent>(m_selected)) {
        c->meshPath = path;
        if (auto* anim = reg.try_get<AnimatorComponent>(m_selected)) anim->currentClip.clear();
        if (m_isPlaying) m_physics.SyncEntityTransform(w, m_selected, true);
    }
}

void StudioApp::BeginCreateAsset(NewAsset kind) {
    m_newAssetKind = kind;
    m_newAssetName = kind == NewAsset::Script ? "NewScript" : kind == NewAsset::Scene ? "NewScene" : kind == NewAsset::VfxPreset ? "NewEffect" : "NewFolder";
    m_openNewAsset = true;
}

void StudioApp::DrawNewAssetModal() {
    if (m_openNewAsset) { m_openNewAsset = false; ImGui::OpenPopup("Create New"); }
    CenterNextModal(420.0f);
    if (!ImGui::BeginPopupModal("Create New", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    const char* extension = "";
    std::string usual;
    switch (m_newAssetKind) {
        case NewAsset::Script:    extension = ".lua";      usual = "scripts"; break;
        case NewAsset::Scene:     extension = Project::kSceneExtension; usual = Project::kSceneFolder; break;
        case NewAsset::VfxPreset: extension = ".vfx.json"; usual = "assets/vfx"; break;
        case NewAsset::Folder:    usual = m_assetFolder.empty() ? "assets" : m_assetFolder; break;
    }
    const bool here = m_assetFolder == usual || m_assetFolder.starts_with(usual + "/");
    const std::string folder = here ? m_assetFolder : usual;

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    bool create = ImGui::InputText("Name", &m_newAssetName, ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string name = MakeSafeFileName(m_newAssetName);
    const std::string path = folder + "/" + name + extension;
    const auto full = name.empty() ? std::nullopt : m_project.ResolvePath(path);
    std::error_code ec;
    const bool taken = full && fs::exists(*full, ec);
    ImGui::TextDisabled("%s", name.empty() ? "Enter a name" : path.c_str());
    if (taken) ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.30f, 1.0f), "This name is already used.");

    ImGui::BeginDisabled(!full || taken);
    create |= ImGui::Button("Create", ImVec2(100, 0));
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0))) ImGui::CloseCurrentPopup();

    bool created = false;
    if (create && full && !taken) {
        switch (m_newAssetKind) {
            case NewAsset::Script:
                created = WriteFileAtomic(*full, "-- " + name + "\nlocal RunService = game:GetService(\"RunService\")\n\nprint(\"Hello from " + name + "\")\n");
                break;
            case NewAsset::Scene: {
                World scene;
                PopulateBaseplateScene(scene);
                created = SaveSceneFile(path, scene, SceneCamera{});
                break;
            }
            case NewAsset::VfxPreset:
                created = SaveVfxPresetFile(path, CreateAnimeSlashExplosionPreset());
                break;
            case NewAsset::Folder:
                created = fs::create_directories(*full, ec);
                break;
        }
        if (!created) Logger::Error("Could not create " + path);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();

    if (created) {
        m_assetFolder = folder;
        m_assetRefreshTime = 0.0;
        if (m_newAssetKind == NewAsset::Script || m_newAssetKind == NewAsset::Scene) OpenAsset(path);
    }
}

// -----------------------------------------------------------------------------
// Asset Browser panel
// -----------------------------------------------------------------------------

void StudioApp::RefreshAssetList() {
    if (glfwGetTime() < m_assetRefreshTime) return;
    m_assetRefreshTime = glfwGetTime() + 1.0; // Also picks up files changed by other programs
    m_assetEntries.clear();
    std::error_code ec;
    fs::path folder = m_project.Root();
    if (!m_assetFolder.empty()) {
        const auto full = m_project.ResolvePath(m_assetFolder);
        if (full && fs::is_directory(*full, ec)) folder = *full;
        else m_assetFolder.clear(); // Deleted meanwhile
    }
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = PathToUtf8(it->path().filename());
        if (name.starts_with('.') || name.ends_with(".tmp")) continue;
        std::error_code entryError;
        const bool isFolder = it->is_directory(entryError);
        m_assetEntries.push_back(AssetEntry{name, isFolder, isFolder ? 0 : it->file_size(entryError)});
    }
    std::sort(m_assetEntries.begin(), m_assetEntries.end(), [](const AssetEntry& a, const AssetEntry& b) {
        return a.isFolder != b.isFolder ? a.isFolder : LowerName(a.name) < LowerName(b.name);
    });
}

void StudioApp::DrawAssetBrowserPanel() {
    if (!ImGui::Begin("Asset Browser")) { ImGui::End(); return; }
    RefreshAssetList();

    // Path bar: MyGame / assets / audio
    std::string goTo = m_assetFolder;
    if (ImGui::SmallButton(m_project.config.name.c_str())) goTo.clear();
    for (size_t start = 0; start < m_assetFolder.size(); ) {
        const size_t end = std::min(m_assetFolder.find('/', start), m_assetFolder.size());
        ImGui::SameLine(0, 4); ImGui::TextDisabled("/"); ImGui::SameLine(0, 4);
        ImGui::PushID(static_cast<int>(end));
        if (ImGui::SmallButton(m_assetFolder.substr(start, end - start).c_str())) goTo = m_assetFolder.substr(0, end);
        ImGui::PopID();
        start = end + 1;
    }
    if (HasFileDialogs()) {
        ImGui::SameLine(0, 16);
        if (ImGui::SmallButton("Import...")) ImportFiles(PickFilesToImport());
    }
    ImGui::Separator();

    std::string toOpen, toInsert;
    if (ImGui::BeginChild("Files")) {
        for (const AssetEntry& entry : m_assetEntries) {
            const std::string path = JoinPath(m_assetFolder, entry.name);
            const FileType type = entry.isFolder ? FileType::Folder : GetFileType(entry.name);
            const FileBadge badge = GetBadge(type);
            ImGui::PushID(entry.name.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, badge.color);
            const std::string label = std::string(badge.text) + " " + entry.name;
            const bool isStartup = path == m_project.config.startupScene;
            if (ImGui::Selectable(label.c_str(), path == m_scenePath, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (entry.isFolder) goTo = path; else toOpen = path;
            }
            ImGui::PopStyleColor();

            if (ImGui::BeginPopupContextItem()) {
                const bool insertable = type == FileType::Script || type == FileType::VfxPreset || type == FileType::Model ||
                                        type == FileType::Audio || entry.name.ends_with(".rml");
                if (entry.isFolder && ImGui::MenuItem("Open")) goTo = path;
                if ((type == FileType::Scene || IsEditableText(type)) && ImGui::MenuItem("Open")) toOpen = path;
                if (insertable && ImGui::MenuItem("Insert into Scene")) toInsert = path;
                if (type == FileType::Scene && ImGui::MenuItem("Use as Startup Scene", nullptr, isStartup)) {
                    m_project.config.startupScene = path;
                    if (!m_project.Save()) Logger::Error("Could not save project.lego.json.");
                }
                if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(path.c_str());
                ImGui::EndPopup();
            }
            if (!entry.isFolder) {
                const std::string size = (isStartup ? "startup   " : "") + FormatFileSize(entry.size);
                ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(size.c_str()).x - 8.0f);
                ImGui::TextDisabled("%s", size.c_str());
            }
            ImGui::PopID();
        }
        if (m_assetEntries.empty()) ImGui::TextDisabled("Empty. Right-click to create something, or drop files here.");

        if (ImGui::BeginPopupContextWindow("FolderMenu", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
            if (ImGui::MenuItem("New Script...")) BeginCreateAsset(NewAsset::Script);
            if (ImGui::MenuItem("New Scene...")) BeginCreateAsset(NewAsset::Scene);
            if (ImGui::MenuItem("New VFX Preset...")) BeginCreateAsset(NewAsset::VfxPreset);
            if (ImGui::MenuItem("New Folder...")) BeginCreateAsset(NewAsset::Folder);
            ImGui::Separator();
            if (HasFileDialogs() && ImGui::MenuItem("Import Files...")) ImportFiles(PickFilesToImport());
            if (ImGui::MenuItem("Show in File Manager")) {
                ShowInFileManager(m_assetFolder.empty() ? m_project.Root() : m_project.ResolvePath(m_assetFolder).value_or(m_project.Root()));
            }
            ImGui::EndPopup();
        }
    }
    ImGui::EndChild();
    ImGui::End();

    if (goTo != m_assetFolder) { m_assetFolder = goTo; m_assetRefreshTime = 0.0; }
    if (!toOpen.empty()) OpenAsset(toOpen);
    if (!toInsert.empty()) InsertAsset(toInsert);
}

} // namespace lego
