// StudioApp: the Project Hub, opening and closing projects, auto-save and crash recovery.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>

#include <imgui_stdlib.h>

#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr double kAutosaveSeconds = 120.0;
const ImVec4 kErrorColor(0.98f, 0.45f, 0.45f, 1.0f);
const ImVec4 kAccentColor(0.24f, 0.48f, 0.78f, 1.0f);

fs::path AutosaveScene(const Project& p) { return p.Root() / Project::kAutosaveFolder / "autosave.scene.json"; }
fs::path AutosaveInfo(const Project& p)  { return p.Root() / Project::kAutosaveFolder / "autosave.json"; }
fs::path AutosaveFiles(const Project& p) { return p.Root() / Project::kAutosaveFolder / "files"; }

bool ContainsIgnoreCase(const std::string& text, const std::string& word) {
    const auto same = [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    };
    return std::search(text.begin(), text.end(), word.begin(), word.end(), same) != text.end();
}

std::string TimeAgo(const fs::path& file) {
    std::error_code ec;
    const auto written = fs::last_write_time(file, ec);
    if (ec) return "earlier";
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(fs::file_time_type::clock::now() - written).count();
    if (minutes < 1) return "less than a minute ago";
    if (minutes < 60) return std::to_string(minutes) + " min ago";
    if (minutes < 60 * 48) return std::to_string(minutes / 60) + " h ago";
    return std::to_string(minutes / 60 / 24) + " days ago";
}

} // namespace

void CenterNextModal(float width) {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(Scaled(width, 0.0f), ImGuiCond_Appearing);
}

// -----------------------------------------------------------------------------
// Opening and closing
// -----------------------------------------------------------------------------

bool StudioApp::OpenProject(const fs::path& folderOrFile) {
    m_hubError.clear();
    Project next;
    if (!next.Open(folderOrFile, m_hubError)) return false;
    if (m_project.IsOpen() && next.Root() == m_project.Root()) { m_showHub = false; return true; }
    ProjectLock lock;
    if (!lock.Acquire(next.Root())) {
        m_hubError = "\"" + next.config.name + "\" is already open in another Studio window.";
        return false;
    }

    CloseProject();
    m_project = std::move(next);
    m_projectLock = std::move(lock);

    std::error_code ec;
    fs::current_path(m_project.Root(), ec); // Every asset path is relative to the project
    if (ec) {
        m_hubError = "Could not enter " + PathToUtf8(m_project.Root()) + ".";
        m_project.Close();
        m_projectLock.Release();
        return false;
    }
    m_ui.Init(); // Now, so it finds the project's own font

    m_project.config.lastOpened = UtcTimestamp();
    m_project.config.engineVersion = VELVET_ENGINE_VERSION;
    if (!m_project.Save()) Logger::Warn("Could not update project.velvet.json. Is the folder read-only?");
    if (!m_openingTeamCopy) m_recent.Add(m_project.Root(), m_project.config.name);

    m_showColliders = m_project.config.templateName == "Physics Sandbox";
    m_assetFolder.clear();
    m_assetRefreshTime = 0.0;
    m_exportFolder.clear();
    m_exportScene.clear();
    m_exportResult = GameExportResult{};

    m_lastAutosaveTime = glfwGetTime();
    glfwSetWindowTitle(m_window, ("StudioVelvet \xE2\x80\x94 " + m_project.config.name + (m_openingTeamCopy ? " (Team Create)" : "")).c_str());
    if (m_openingTeamCopy) return true; // The scene comes from the host

    const std::vector<std::string> scenes = m_project.ListScenes();
    std::string first = m_project.config.startupScene;
    if (std::find(scenes.begin(), scenes.end(), first) == scenes.end() && !scenes.empty()) first = scenes.front();
    if (!OpenScene(first)) {
        PopulateBaseplateScene(m_editWorld);
        MarkSceneSaved();
        m_scenePath.clear();
        Logger::Warn("Started with an empty scene. Save it to keep it.");
    }

    std::string info;
    m_recoveryPending = ReadFile(AutosaveInfo(m_project), info);
    m_showHub = false;
    Logger::Info("Opened project: " + PathToUtf8(m_project.Root()));
    if (m_project.config.IsCloudProject()) StartCloudSession();
    return true;
}

// Callers first deal with unsaved work (see RunGuarded).
void StudioApp::CloseProject() {
    if (!m_project.IsOpen()) return;
    if (!m_openingTeamCopy) {
        StopCloudSession(true);
        m_collab.Leave(); // First: closing the scene is not an edit
    }
    m_isTeamCopy = false;
    ExitPlayMode();
    ClearEditRuntime();
    if (!m_recoveryPending) RemoveAutosave();
    m_ui.Shutdown();
    m_anim.Shutdown(); // Forgets loaded models: the next project can have others with the same name
    m_vfx.ClearAssetCache();
    m_renderer.ReloadShaders();
    m_editWorld.ResetEmpty();
    m_selection.Clear();
    ClearUndo();
    m_activeScript = entt::null;
    m_openFiles.clear();
    m_activeFile = -1;
    m_scenePath.clear();
    m_recoveryPending = false;
    m_project.Close();
    m_projectLock.Release();
}

void StudioApp::RunGuarded(std::function<void()> action) {
    m_unsavedItems.clear();
    if (m_project.IsOpen() && HasUnsavedChanges()) m_unsavedItems.push_back(m_scenePath.empty() ? "Unsaved scene" : m_scenePath);
    for (const OpenTextFile& f : m_openFiles) if (f.text != f.saved) m_unsavedItems.push_back(f.path);
    if (m_unsavedItems.empty()) { action(); return; }
    m_guardedAction = std::move(action);
    m_openUnsavedModal = true;
}

void StudioApp::DrawUnsavedModal() {
    if (m_openUnsavedModal) { m_openUnsavedModal = false; ImGui::OpenPopup("Unsaved Changes"); }
    CenterNextModal(440.0f);
    if (!ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::Text("These have changes that are not saved:");
    for (const std::string& item : m_unsavedItems) ImGui::BulletText("%s", item.c_str());
    ImGui::Spacing();

    std::function<void()> run;
    bool close = false;
    if (ImGui::Button("Save All", Scaled(110, 0))) {
        close = true;
        bool ok = SaveAllFiles();
        if (HasUnsavedChanges()) SaveScene(); // Asks for a name if the scene has none
        ok = ok && !HasUnsavedChanges();
        if (ok) run = std::move(m_guardedAction);
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't Save", Scaled(110, 0))) { close = true; run = std::move(m_guardedAction); }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", Scaled(110, 0))) close = true;
    if (close) { m_guardedAction = nullptr; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
    if (run) run();
}

// -----------------------------------------------------------------------------
// Auto-save
// -----------------------------------------------------------------------------

void StudioApp::RemoveAutosave() {
    std::error_code ec;
    fs::remove(AutosaveInfo(m_project), ec);
    fs::remove(AutosaveScene(m_project), ec);
    fs::remove_all(AutosaveFiles(m_project), ec);
}

void StudioApp::UpdateAutosave() {
    if (!m_project.IsOpen() || IsGuest() || m_recoveryPending || glfwGetTime() - m_lastAutosaveTime < kAutosaveSeconds) return;
    m_lastAutosaveTime = glfwGetTime();

    bool dirty = HasUnsavedChanges();
    for (const OpenTextFile& f : m_openFiles) dirty |= f.text != f.saved;
    std::error_code ec;
    if (!dirty) { RemoveAutosave(); return; } // An autosave on disk always means "work that was not saved"

    fs::remove_all(AutosaveFiles(m_project), ec);
    bool ok = WriteFileAtomic(AutosaveScene(m_project), SerializeScene(m_editWorld, CurrentSceneCamera(), true));
    for (const OpenTextFile& f : m_openFiles) {
        if (f.text != f.saved) ok &= WriteFileAtomic(AutosaveFiles(m_project) / PathFromUtf8(f.path), f.text);
    }
    ok = ok && WriteFileAtomic(AutosaveInfo(m_project), "{ \"Scene\": " + JsonEscape(m_scenePath) + ", \"SavedAt\": " + JsonEscape(UtcTimestamp()) + " }\n");
    if (ok) Logger::Info("Auto-saved.");
    else Logger::Warn("Auto-save failed. Is the disk full or the project folder read-only?");
}

void StudioApp::DrawRecoveryModal() {
    if (m_recoveryPending && !ImGui::IsPopupOpen("Recover Unsaved Work")) ImGui::OpenPopup("Recover Unsaved Work");
    CenterNextModal(460.0f);
    if (!ImGui::BeginPopupModal("Recover Unsaved Work", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::Text("Studio closed before your last changes were saved.");
    ImGui::TextDisabled("Auto-save from %s", TimeAgo(AutosaveInfo(m_project)).c_str());
    ImGui::Spacing();

    bool done = false;
    if (ImGui::Button("Restore", Scaled(110, 0))) {
        std::string info;
        JsonValue root;
        ReadFile(AutosaveInfo(m_project), info);
        JsonParser(info).Parse(root);
        std::string scene;
        if (const JsonValue* j = root.Get("Scene")) scene = j->AsStr("");
        if (!m_project.ResolvePath(scene)) scene.clear();

        // Open the saved version first: the restored one then counts as "changed"
        if (!scene.empty() && scene != m_scenePath) OpenScene(scene);
        World restored;
        SceneCamera camera;
        if (LoadSceneFile(PathToUtf8(AutosaveScene(m_project)), restored, camera)) {
            ReplaceEditWorld(restored, camera);
            m_scenePath = scene;
            Logger::Info("Restored the auto-saved scene. Press Ctrl+S to keep it.");
        }
        std::error_code ec;
        const fs::path files = AutosaveFiles(m_project);
        for (fs::recursive_directory_iterator it(files, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::string text;
            if (!it->is_regular_file(ec) || !ReadFile(it->path(), text)) continue;
            const int index = LoadTextFile(PathToUtf8(it->path().lexically_relative(files)));
            if (index >= 0) m_openFiles[static_cast<size_t>(index)].text = text;
        }
        done = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard", Scaled(110, 0))) done = true;
    if (done) {
        RemoveAutosave();
        m_recoveryPending = false;
        m_lastAutosaveTime = glfwGetTime() - kAutosaveSeconds; // Save restored work again right away
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// -----------------------------------------------------------------------------
// Hub screen
// -----------------------------------------------------------------------------

void StudioApp::ShowHub() {
    ExitPlayMode();
    m_hubError.clear();
    m_recent.Load();
    m_showHub = true;
}

void StudioApp::DrawHub() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Scaled(48.0f, 36.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    const bool open = BeginPanel("Project Hub", ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(2);
    if (!open) { ImGui::End(); return; }

    ImGui::PushFont(m_fonts.bold, m_fontSize * 2.0f);
    ImGui::TextUnformatted("StudioVelvet");
    ImGui::PopFont();
    ImGui::TextDisabled("Version %s", VELVET_ENGINE_VERSION);
    ImGui::Dummy(Scaled(0, 10));

    const ImVec2 bigButton = Scaled(200, 36);
    if (PrimaryButton("New Project...", bigButton)) {
        m_newProjectName = "My Game";
        if (m_newProjectFolder.empty()) m_newProjectFolder = PathToUtf8(GetDefaultProjectsDir());
        m_newProjectError.clear();
        ImGui::OpenPopup("New Project");
    }
    ImGui::SameLine();
    fs::path toOpen;
    if (ImGui::Button("Open Existing Project...", bigButton)) {
        if (HasFileDialogs()) toOpen = PickProjectFile();
        else ImGui::OpenPopup("Open Project");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_collab.IsActive());
    if (ImGui::Button("Join a Friend...", bigButton)) m_openJoin = true;
    ImGui::SameLine();
    if (ImGui::Button("Cloud Project...", bigButton)) {
        m_cloudError.clear();
        if (m_cloudCloneFolder.empty()) m_cloudCloneFolder = PathToUtf8(GetDefaultProjectsDir());
        m_openCloudModal = true;
    }
    ImGui::EndDisabled();
    if (m_project.IsOpen()) {
        ImGui::SameLine();
        if (ImGui::Button(("Back to " + m_project.config.name).c_str(), ImVec2(0, bigButton.y))) m_showHub = false;
    }
    if (!m_hubError.empty()) {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(IconColorOnTheme(kErrorColor), "%s", m_hubError.c_str());
        ImGui::PopTextWrapPos();
    }

    CenterNextModal(560.0f);
    if (ImGui::BeginPopupModal("Open Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputTextWithHint("##Path", "/path/to/project.velvet.json", &m_openProjectPath);
        if (ImGui::Button("Open", Scaled(110, 0))) { toOpen = PathFromUtf8(m_openProjectPath); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", Scaled(110, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    DrawNewProjectModal();

    ImGui::Dummy(Scaled(0, 14));
    ImGui::SeparatorText("Recent Projects");
    SearchField("HubSearch", "Search", m_hubSearch, 320.0f * UiScale());
    ImGui::Dummy(Scaled(0, 4));

    std::string toRemove;
    int shown = 0;
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_PadOuterX;
    if (ImGui::BeginTable("Recent", 3, flags, Scaled(0, -4))) {
        ImGui::TableSetupColumn("Project", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Opened", ImGuiTableColumnFlags_WidthFixed, 110.0f * UiScale());
        ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, 280.0f * UiScale());
        for (const RecentProject& p : m_recent.Items()) {
            if (!m_hubSearch.empty() && !ContainsIgnoreCase(p.name, m_hubSearch) && !ContainsIgnoreCase(p.path, m_hubSearch)) continue;
            ++shown;
            ImGui::PushID(p.path.c_str());
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 48.0f * UiScale());
            ImGui::TableNextColumn();
            ImGui::PushFont(m_fonts.bold, 0.0f);
            ImGui::TextUnformatted(p.name.c_str());
            ImGui::PopFont();
            if (p.isCloud) {
                ImGui::SameLine();
                ImGui::TextColored(IconColorOnTheme(ImVec4(0.35f, 0.92f, 0.45f, 1.0f)), "[Cloud]");
            }
            if (p.missing) ImGui::TextColored(IconColorOnTheme(kErrorColor), "Not found: %s", p.path.c_str());
            else ImGui::TextDisabled("%s", p.path.c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", p.lastOpened.substr(0, 10).c_str());
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(p.missing);
            if (ImGui::Button("Open", Scaled(64, 0))) toOpen = PathFromUtf8(p.path);
            ImGui::SameLine();
            if (ImGui::Button("Open Folder")) ShowInFileManager(PathFromUtf8(p.path));
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Remove")) toRemove = p.path;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Only removes it from this list. The files stay.");
            ImGui::PopID();
        }
        if (shown == 0) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled(m_recent.Items().empty() ? "Projects you open will be listed here." : "No project matches the search.");
        }
        ImGui::EndTable();
    }
    ImGui::End();

    if (!toRemove.empty()) m_recent.Remove(toRemove);
    if (!toOpen.empty()) RunGuarded([this, toOpen] { OpenProject(toOpen); });
}

void StudioApp::DrawNewProjectModal() {
    CenterNextModal(600.0f);
    if (!ImGui::BeginPopupModal("New Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::PushItemWidth(430.0f * UiScale());
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputText("Name", &m_newProjectName);
    ImGui::InputText("##Folder", &m_newProjectFolder);
    ImGui::PopItemWidth();
    if (HasFileDialogs()) {
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) {
            if (const fs::path picked = PickFolder("Where should the project folder go?"); !picked.empty()) m_newProjectFolder = PathToUtf8(picked);
        }
    }
    const std::string folderName = MakeSafeFileName(m_newProjectName);
    const fs::path target = PathFromUtf8(m_newProjectFolder) / PathFromUtf8(folderName);
    ImGui::TextDisabled("Creates %s", PathToUtf8(target).c_str());

    ImGui::SeparatorText("Template");
    for (int i = 0; i < static_cast<int>(std::size(kProjectTemplates)); ++i) {
        ImGui::PushID(i);
        ImGui::RadioButton(kProjectTemplates[i].name, &m_newProjectTemplate, i);
        ImGui::Indent(26.0f);
        ImGui::PushTextWrapPos(570.0f * UiScale());
        ImGui::TextDisabled("%s", kProjectTemplates[i].description);
        ImGui::PopTextWrapPos();
        ImGui::Unindent(26.0f);
        ImGui::PopID();
    }
    if (!m_newProjectError.empty()) {
        ImGui::PushTextWrapPos(570.0f * UiScale());
        ImGui::TextColored(IconColorOnTheme(kErrorColor), "%s", m_newProjectError.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Separator();
    ImGui::BeginDisabled(folderName.empty());
    if (ImGui::Button("Create", Scaled(110, 0))) {
        Project created;
        if (!target.is_absolute()) {
            m_newProjectError = "Enter the full path of a folder.";
        } else if (CreateProject(created, target, m_newProjectName, kProjectTemplates[m_newProjectTemplate], m_newProjectError)) {
            const fs::path root = created.Root();
            RunGuarded([this, root] { OpenProject(root); });
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", Scaled(110, 0))) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace velvet
