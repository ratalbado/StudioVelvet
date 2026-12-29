// StudioApp: the Asset Browser, importing files, and editing text files of the project.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cctype>

#include <imgui_stdlib.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr std::uintmax_t kMaxTextFile = 4u * 1024u * 1024u;
constexpr const char* kDragDropAssetPayload = "VELVET_ASSET_PATH";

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

struct FileIcon { Icon icon; ImVec4 color; };
FileIcon GetFileIcon(FileType type) {
    switch (type) {
        case FileType::Folder:    return {Icon::Folder, {0.96f, 0.76f, 0.36f, 1.0f}};
        case FileType::Scene:     return {Icon::Workspace, {0.36f, 0.80f, 0.52f, 1.0f}};
        case FileType::Script:    return {Icon::Script, {0.72f, 0.58f, 0.98f, 1.0f}};
        case FileType::Ui:        return {Icon::ScreenGui, {0.96f, 0.62f, 0.86f, 1.0f}};
        case FileType::Shader:    return {Icon::Code, {0.45f, 0.80f, 0.95f, 1.0f}};
        case FileType::VfxPreset: return {Icon::Vfx, {1.00f, 0.55f, 0.26f, 1.0f}};
        case FileType::Model:     return {Icon::MeshPart, {0.32f, 0.86f, 0.80f, 1.0f}};
        case FileType::Audio:     return {Icon::Sound, {0.52f, 0.90f, 0.56f, 1.0f}};
        case FileType::Image:     return {Icon::Picture, {0.95f, 0.82f, 0.35f, 1.0f}};
        case FileType::Text:
        case FileType::Other:     break;
    }
    return {Icon::File, {0.70f, 0.74f, 0.80f, 1.0f}};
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
    m_cloudDirty = true;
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
        case FileType::VfxPreset: m_vfx.ReloadAsset(path); break;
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
        if (path.empty() || IsBuiltInAsset(path) || (kind == AssetKind::VfxPreset && FindVfxBuiltinPreset(path))) return;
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

bool StudioApp::ApplyAssetToEntity(entt::entity entity, const std::string& path) {
    World& w = ActiveWorld();
    if (!w.IsValid(entity) || LockedByTeammate(entity)) return false;
    auto& reg = w.Registry();
    const FileType type = GetFileType(path);

    if (type == FileType::Audio && reg.all_of<SoundComponent>(entity)) {
        RecordEdit("Assign audio", [&] {
            m_undo.Track(w, w.GetUuid(entity));
            reg.get<SoundComponent>(entity).audioPath = path;
        });
        ShowPill("Assigned \"" + AssetDisplayName(path) + "\" to " + reg.get<InstanceComponent>(entity).name);
        return true;
    }
    if (type == FileType::Model && reg.all_of<MeshPartComponent>(entity)) {
        RecordEdit("Assign mesh", [&] {
            m_undo.Track(w, w.GetUuid(entity));
            reg.get<MeshPartComponent>(entity).meshPath = path;
            if (auto* anim = reg.try_get<AnimatorComponent>(entity)) anim->currentClip.clear();
            m_anim.ReloadMesh(path);
            if (m_isPlaying) m_physics.SyncEntityTransform(w, entity, true);
        });
        ShowPill("Assigned \"" + AssetDisplayName(path) + "\" to " + reg.get<InstanceComponent>(entity).name);
        return true;
    }
    if (type == FileType::VfxPreset && reg.all_of<VfxSystemComponent>(entity)) {
        VfxSystemComponent loaded;
        if (!LoadVfxPresetFile(path, loaded)) return false;
        RecordEdit("Assign VFX preset", [&] {
            m_undo.Track(w, w.GetUuid(entity));
            auto& vfx = reg.get<VfxSystemComponent>(entity);
            loaded.attachBone = vfx.attachBone;
            vfx = std::move(loaded);
            m_vfx.Reset(w, entity);
        });
        ShowPill("Loaded VFX \"" + AssetDisplayName(path) + "\"");
        return true;
    }
    if (type == FileType::Ui && reg.all_of<ScreenGuiComponent>(entity)) {
        RecordEdit("Assign UI document", [&] {
            m_undo.Track(w, w.GetUuid(entity));
            reg.get<ScreenGuiComponent>(entity).documentPath = path;
            m_ui.ReloadAll(w);
        });
        ShowPill("Assigned UI \"" + AssetDisplayName(path) + "\"");
        return true;
    }
    if (type == FileType::Script && reg.all_of<ScriptComponent>(entity)) {
        RecordEdit("Assign script file", [&] {
            m_undo.Track(w, w.GetUuid(entity));
            auto& sc = reg.get<ScriptComponent>(entity);
            sc.filePath = path;
            sc.source.clear();
        });
        ShowPill("Linked script \"" + AssetDisplayName(path) + "\"");
        return true;
    }
    return false;
}

void StudioApp::ImportSfxIntoSoundService(const std::vector<fs::path>& files) {
    if (!m_project.IsOpen() || files.empty()) return;
    World& w = ActiveWorld();
    const entt::entity ss = w.GetSoundService();
    int importedCount = 0;
    std::string lastName;

    for (const fs::path& file : files) {
        if (GetFileType(PathToUtf8(file.filename())) != FileType::Audio) continue;
        const std::string rel = ImportFile(file, "assets/audio");
        if (rel.empty()) continue;

        const std::string display = AssetDisplayName(rel);
        // If a Sound with this name already exists in SoundService, update it; otherwise insert a new Sound!
        const entt::entity existing = w.FindFirstChild(ss, display, false);
        RecordEdit("Import SFX", [&] {
            if (existing != entt::null && w.Registry().all_of<SoundComponent>(existing)) {
                m_undo.Track(w, w.GetUuid(existing));
                w.Registry().get<SoundComponent>(existing).audioPath = rel;
                Select(existing);
            } else {
                InsertEntity(ClassType::Sound, ss);
                const entt::entity e = Selected();
                if (w.IsValid(e) && w.Registry().all_of<SoundComponent>(e)) {
                    w.Registry().get<InstanceComponent>(e).name = display;
                    auto& sc = w.Registry().get<SoundComponent>(e);
                    sc.audioPath = rel;
                    sc.group = "SFX";
                }
            }
        });
        m_explorerOpen[w.GetUuid(ss)] = true;
        lastName = display;
        ++importedCount;
    }

    if (importedCount == 1) {
        ShowPill("Imported SFX \"" + lastName + "\" into SoundService");
        m_assetFolder = "assets/audio";
        m_assetRefreshTime = 0.0;
    } else if (importedCount > 1) {
        ShowPill("Imported " + std::to_string(importedCount) + " SFX into SoundService");
        m_assetFolder = "assets/audio";
        m_assetRefreshTime = 0.0;
    }
}

void StudioApp::ImportFiles(const std::vector<fs::path>& files) {
    if (!m_project.IsOpen() || files.empty()) return;
    const entt::entity sel = Selected();

    // If dragging a single file directly while a compatible entity is selected, import & assign it immediately!
    if (files.size() == 1 && ActiveWorld().IsValid(sel)) {
        const std::string usual = AssetFolderForFile(files.front());
        const bool here = m_assetFolder == usual || m_assetFolder.starts_with(usual + "/");
        const std::string imported = ImportFile(files.front(), here ? m_assetFolder : usual);
        if (!imported.empty()) {
            if (!here) m_assetFolder = usual;
            if (ApplyAssetToEntity(sel, imported)) return;
            if (GetFileType(imported) == FileType::Audio) {
                World& w = ActiveWorld();
                const entt::entity ss = w.GetSoundService();
                const std::string display = AssetDisplayName(imported);
                RecordEdit("Import SFX", [&] {
                    InsertEntity(ClassType::Sound, ss);
                    const entt::entity e = Selected();
                    if (w.IsValid(e) && w.Registry().all_of<SoundComponent>(e)) {
                        w.Registry().get<InstanceComponent>(e).name = display;
                        auto& sc = w.Registry().get<SoundComponent>(e);
                        sc.audioPath = imported;
                        sc.group = "SFX";
                    }
                });
                m_explorerOpen[w.GetUuid(ss)] = true;
                ShowPill("Imported SFX \"" + display + "\" into SoundService");
            }
        }
        return;
    }

    std::vector<fs::path> audioBatch;
    for (const fs::path& file : files) {
        if (GetFileType(PathToUtf8(file.filename())) == FileType::Audio) {
            audioBatch.push_back(file);
            continue;
        }
        const std::string usual = AssetFolderForFile(file);
        const bool here = m_assetFolder == usual || m_assetFolder.starts_with(usual + "/");
        if (!ImportFile(file, here ? m_assetFolder : usual).empty() && !here) m_assetFolder = usual;
    }
    if (!audioBatch.empty()) ImportSfxIntoSoundService(audioBatch);
}

void StudioApp::OpenAsset(const std::string& path) {
    const FileType type = GetFileType(path);
    if (type == FileType::Scene) {
        OpenSceneGuarded(path);
    } else if (IsEditableText(type)) {
        const int index = LoadTextFile(path);
        if (index >= 0) { m_activeFile = index; m_focusScriptEditor = true; }
    } else if (type == FileType::Audio) {
        m_audio.PlayOneShot(&ActiveWorld(), path);
        ShowPill("Previewing \"" + AssetDisplayName(path) + "\"");
    } else if (type == FileType::Model || type == FileType::VfxPreset) {
        InsertAsset(path);
    } else {
        Logger::Info("To use " + path + ", drag it onto an Instance or Property.");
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
    VfxSystemComponent preset;
    if (cls == ClassType::VfxSystem && !LoadVfxPresetFile(path, preset)) return;
    RecordEdit("Insert file", [&] {
        InsertEntity(cls, Selected());
        const entt::entity e = Selected();
        if (!w.IsValid(e)) return;
        auto& reg = w.Registry();
        const std::string name = PathToUtf8(PathFromUtf8(path).filename());
        reg.get<InstanceComponent>(e).name = name.substr(0, name.find('.', 1));
        if (auto* c = reg.try_get<VfxSystemComponent>(e)) *c = std::move(preset);
        if (auto* c = reg.try_get<ScriptComponent>(e)) { c->filePath = path; c->source.clear(); }
        if (auto* c = reg.try_get<ScreenGuiComponent>(e)) c->documentPath = path;
        if (auto* c = reg.try_get<SoundComponent>(e)) c->audioPath = path;
        if (auto* c = reg.try_get<MeshPartComponent>(e)) {
            c->meshPath = path;
            if (auto* anim = reg.try_get<AnimatorComponent>(e)) anim->currentClip.clear();
            if (m_isPlaying) m_physics.SyncEntityTransform(w, e, true);
        }
    });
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
    if (taken) ImGui::TextColored(IconColorOnTheme(ImVec4(0.98f, 0.78f, 0.30f, 1.0f)), "This name is already used.");

    ImGui::BeginDisabled(!full || taken);
    create |= ImGui::Button("Create", Scaled(100, 0));
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", Scaled(100, 0))) ImGui::CloseCurrentPopup();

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
    if (!BeginPanel("Asset Browser")) { ImGui::End(); return; }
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
        ImGui::SameLine(0, 14);
        if (ImGui::SmallButton("+ Import SFX")) ImportSfxIntoSoundService(PickAudioFilesToImport());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Import audio files straight into SoundService — no path typing!");
        ImGui::SameLine(0, 6);
        if (ImGui::SmallButton("Import...")) ImportFiles(PickFilesToImport());
    }
    ImGui::Separator();

    std::string toOpen, toInsert, toPreview;
    if (ImGui::BeginChild("Files")) {
        for (const AssetEntry& entry : m_assetEntries) {
            const std::string path = JoinPath(m_assetFolder, entry.name);
            const FileType type = entry.isFolder ? FileType::Folder : GetFileType(entry.name);
            const FileIcon icon = GetFileIcon(type);
            ImGui::PushID(entry.name.c_str());
            if (type == FileType::Audio) {
                if (IconButton("Preview", Icon::Play, "Play SFX preview")) toPreview = path;
                ImGui::SameLine(0, 4);
            }
            IconText(icon.icon, ImGui::GetColorU32(IconColorOnTheme(icon.color)));
            const bool isStartup = path == m_project.config.startupScene;
            if (ImGui::Selectable(entry.name.c_str(), path == m_scenePath, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (entry.isFolder) goTo = path; else toOpen = path;
            }

            // Drag any asset directly onto a Property picker or Explorer Instance!
            if (!entry.isFolder && ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload(kDragDropAssetPayload, path.c_str(), path.size() + 1);
                ImGui::Text("Use \"%s\"", AssetDisplayName(path).c_str());
                ImGui::EndDragDropSource();
            }

            if (ImGui::BeginPopupContextItem()) {
                const bool insertable = type == FileType::Script || type == FileType::VfxPreset || type == FileType::Model ||
                                        type == FileType::Audio || entry.name.ends_with(".rml");
                if (entry.isFolder && ImGui::MenuItem("Open")) goTo = path;
                if ((type == FileType::Scene || IsEditableText(type)) && ImGui::MenuItem("Open")) toOpen = path;
                if (type == FileType::Audio && ImGui::MenuItem("Play Preview")) toPreview = path;
                if (insertable && ImGui::MenuItem("Insert into Scene")) toInsert = path;
                if (ActiveWorld().IsValid(Selected()) && ImGui::MenuItem("Assign to Selected")) ApplyAssetToEntity(Selected(), path);
                if (type == FileType::Scene && ImGui::MenuItem("Use as Startup Scene", nullptr, isStartup)) {
                    m_project.config.startupScene = path;
                    if (!m_project.Save()) Logger::Error("Could not save project.velvet.json.");
                }
                if (ImGui::MenuItem("Copy Name")) ImGui::SetClipboardText(AssetDisplayName(path).c_str());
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
            if (HasFileDialogs() && ImGui::MenuItem("Import SFX into SoundService...")) ImportSfxIntoSoundService(PickAudioFilesToImport());
            if (HasFileDialogs() && ImGui::MenuItem("Import Files...")) ImportFiles(PickFilesToImport());
            ImGui::Separator();
            if (ImGui::MenuItem("New Script...")) BeginCreateAsset(NewAsset::Script);
            if (ImGui::MenuItem("New Scene...")) BeginCreateAsset(NewAsset::Scene);
            if (ImGui::MenuItem("New VFX Preset...")) BeginCreateAsset(NewAsset::VfxPreset);
            if (ImGui::MenuItem("New Folder...")) BeginCreateAsset(NewAsset::Folder);
            ImGui::Separator();
            if (ImGui::MenuItem("Show in File Manager")) {
                ShowInFileManager(m_assetFolder.empty() ? m_project.Root() : m_project.ResolvePath(m_assetFolder).value_or(m_project.Root()));
            }
            ImGui::EndPopup();
        }
    }
    ImGui::EndChild();
    ImGui::End();

    if (goTo != m_assetFolder) { m_assetFolder = goTo; m_assetRefreshTime = 0.0; }
    if (!toPreview.empty()) { m_audio.PlayOneShot(&ActiveWorld(), toPreview); ShowPill("Previewing \"" + AssetDisplayName(toPreview) + "\""); }
    if (!toOpen.empty()) OpenAsset(toOpen);
    if (!toInsert.empty()) InsertAsset(toInsert);
}

} // namespace velvet
