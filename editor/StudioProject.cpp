// StudioApp: scene files (File > Open / Save) and the Export Game window.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

#include <imgui_stdlib.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"

namespace fs = std::filesystem;

namespace lego {

namespace {

constexpr const char* kSceneFolder    = "assets/scenes";
constexpr const char* kSceneExtension = ".scene.json";

std::vector<std::string> ListSceneFiles() {
    std::vector<std::string> scenes;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(kSceneFolder, ec)) {
        const std::string path = PathToUtf8(entry.path());
        if (path.ends_with(kSceneExtension)) scenes.push_back(path);
    }
    std::sort(scenes.begin(), scenes.end());
    return scenes;
}

void CenterNextModal(float width) {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Appearing);
}

} // namespace

SceneCamera StudioApp::CurrentSceneCamera() const {
    return SceneCamera{m_camera.position, m_camera.yawDeg, m_camera.pitchDeg, m_camera.fovDeg};
}

void StudioApp::ClearEditRuntime() {
    m_ui.UnloadAll();
    m_audio.StopWorld(&m_editWorld);
    m_vfx.ClearWorldRuntime(&m_editWorld);
    m_anim.ClearWorldRuntime(&m_editWorld);
}

// Moving the camera does not count as a change, so it is left out of the comparison.
void StudioApp::MarkSceneSaved() { m_savedScene = SerializeScene(m_editWorld, SceneCamera{}); }
bool StudioApp::HasUnsavedChanges() const { return SerializeScene(m_editWorld, SceneCamera{}) != m_savedScene; }

void StudioApp::OpenScene(const std::string& path) {
    World loaded;
    SceneCamera camera;
    if (!LoadSceneFile(path, loaded, camera)) return; // Reason is in the Output panel

    ClearEditRuntime();
    loaded.CloneTo(m_editWorld);
    m_anim.Update(m_editWorld, 0.0f);
    m_camera.position = camera.position;
    m_camera.yawDeg   = camera.yawDeg;
    m_camera.pitchDeg = camera.pitchDeg;
    m_camera.fovDeg   = camera.fovDeg;
    m_selected = entt::null;
    m_activeScript = entt::null;
    m_selectedEmitterIdx = 0;
    m_scenePath = path;
    MarkSceneSaved();
    Logger::Info("Opened scene: " + path);
}

void StudioApp::SaveScene() {
    if (m_scenePath.empty()) { m_openSaveAs = true; return; }
    if (!SaveSceneFile(m_scenePath, m_editWorld, CurrentSceneCamera())) return;
    MarkSceneSaved();
    Logger::Info("Saved scene: " + m_scenePath);
}

void StudioApp::DrawFileMenuSceneItems() {
    if (ImGui::BeginMenu("Open Scene", !m_isPlaying)) {
        const std::vector<std::string> scenes = ListSceneFiles();
        if (scenes.empty()) ImGui::TextDisabled("No saved scenes yet");
        for (const std::string& path : scenes) {
            if (!ImGui::MenuItem(path.c_str(), nullptr, path == m_scenePath)) continue;
            if (HasUnsavedChanges()) m_pendingOpenPath = path; // Ask first
            else OpenScene(path);
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, !m_isPlaying)) SaveScene();
    if (ImGui::MenuItem("Save Scene As...", nullptr, false, !m_isPlaying)) m_openSaveAs = true;
    ImGui::Separator();
    if (ImGui::MenuItem("Export Game...", nullptr, false, !m_isPlaying)) m_openExport = true;
}

void StudioApp::DrawSceneModals() {
    // --- Save Scene As ---
    if (m_openSaveAs) {
        m_openSaveAs = false;
        m_saveAsName = m_scenePath.empty() ? "main" : PathToUtf8(PathFromUtf8(m_scenePath).filename());
        if (m_saveAsName.ends_with(kSceneExtension)) m_saveAsName.resize(m_saveAsName.size() - std::string(kSceneExtension).size());
        ImGui::OpenPopup("Save Scene As");
    }
    CenterNextModal(420.0f);
    if (ImGui::BeginPopupModal("Save Scene As", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool save = ImGui::InputText("Name", &m_saveAsName, ImGuiInputTextFlags_EnterReturnsTrue);

        const std::string name = MakeSafeFileName(m_saveAsName);
        const std::string path = std::string(kSceneFolder) + "/" + name + kSceneExtension;
        std::error_code ec;
        const bool replaces = !name.empty() && path != m_scenePath && fs::exists(PathFromUtf8(path), ec);
        ImGui::TextDisabled("%s", name.empty() ? "Enter a name" : path.c_str());
        if (replaces) ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.30f, 1.0f), "A scene with this name exists and will be replaced.");

        ImGui::BeginDisabled(name.empty());
        save |= ImGui::Button(replaces ? "Replace" : "Save", ImVec2(100, 0));
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool cancel = ImGui::Button("Cancel", ImVec2(100, 0));
        if (save && !name.empty()) {
            const std::string previous = m_scenePath;
            m_scenePath = path;
            SaveScene();
            if (HasUnsavedChanges()) m_scenePath = previous; // The write failed
            ImGui::CloseCurrentPopup();
        } else if (cancel) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // --- Unsaved changes ---
    if (!m_pendingOpenPath.empty() && !ImGui::IsPopupOpen("Unsaved Changes")) ImGui::OpenPopup("Unsaved Changes");
    CenterNextModal(420.0f);
    if (ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("The current scene has changes that are not saved.");
        if (ImGui::Button("Open Without Saving")) {
            OpenScene(m_pendingOpenPath);
            m_pendingOpenPath.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            m_pendingOpenPath.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    DrawExportModal();
}

void StudioApp::DrawExportModal() {
    if (m_openExport) {
        m_openExport = false;
        m_exportResult = GameExportResult{};
        m_exportScenes = ListSceneFiles();
        ImGui::OpenPopup("Export Game");
    }
    CenterNextModal(560.0f);
    if (!ImGui::BeginPopupModal("Export Game", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    GameManifest& m = m_export.manifest;
    ImGui::PushItemWidth(360.0f);
    ImGui::InputText("Game Name", &m.gameName);

    const char* currentLabel = "(Scene open in Studio)";
    if (ImGui::BeginCombo("Startup Scene", m_exportScene.empty() ? currentLabel : m_exportScene.c_str())) {
        if (ImGui::Selectable(currentLabel, m_exportScene.empty())) m_exportScene.clear();
        for (const std::string& path : m_exportScenes) {
            if (ImGui::Selectable(path.c_str(), path == m_exportScene)) m_exportScene = path;
        }
        ImGui::EndCombo();
    }

    int size[2] = {m.windowWidth, m.windowHeight};
    if (ImGui::InputInt2("Window Width / Height", size)) {
        m.windowWidth  = size[0];
        m.windowHeight = size[1];
    }
    if (ImGui::BeginCombo("Quality Preset", GraphicsQualityToString(m.graphics.quality))) {
        for (GraphicsQuality q : {GraphicsQuality::Potato, GraphicsQuality::Low, GraphicsQuality::Medium, GraphicsQuality::High}) {
            if (ImGui::Selectable(GraphicsQualityToString(q), q == m.graphics.quality)) m.graphics.SetQuality(q);
        }
        ImGui::EndCombo();
    }
    // Follows the game name until the user types a folder of their own
    std::string outputDir = m_exportFolder.empty() ? "exports/" + MakeSafeFileName(m.gameName) : m_exportFolder;
    if (ImGui::InputText("Output Folder", &outputDir)) m_exportFolder = outputDir;
    ImGui::PopItemWidth();

    ImGui::Checkbox("Start in fullscreen", &m.graphics.fullscreen);
    ImGui::SameLine(); ImGui::Checkbox("VSync", &m.graphics.vsync);
    ImGui::SameLine(); ImGui::Checkbox("Include unused assets", &m_export.includeAllAssets);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Normally only files the scene, scripts and HUD refer to are copied.");

    ImGui::Separator();
    if (ImGui::Button("Export", ImVec2(110, 0))) {
        m_export.outputDir = outputDir;
        RunExport();
    }
    if (m_exportResult.ok) {
        ImGui::SameLine();
        if (ImGui::Button("Launch Exported Game")) {
            if (LaunchExportedGame(m_exportResult.gameExe)) Logger::Info("Launched " + PathToUtf8(m_exportResult.gameExe));
            else Logger::Error("Could not launch " + PathToUtf8(m_exportResult.gameExe));
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Close", ImVec2(110, 0))) ImGui::CloseCurrentPopup();

    ImGui::PushTextWrapPos(540.0f);
    if (m_exportResult.ok) {
        ImGui::TextColored(ImVec4(0.35f, 0.92f, 0.45f, 1.0f), "Exported %d files, %s total",
                           m_exportResult.fileCount, FormatFileSize(m_exportResult.totalBytes).c_str());
        ImGui::TextUnformatted(PathToUtf8(m_exportResult.gameExe).c_str());
        for (const std::string& w : m_exportResult.warnings) ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.30f, 1.0f), "%s", w.c_str());
    } else if (!m_exportResult.error.empty()) {
        ImGui::TextColored(ImVec4(0.98f, 0.38f, 0.38f, 1.0f), "%s", m_exportResult.error.c_str());
    }
    ImGui::PopTextWrapPos();
    ImGui::EndPopup();
}

void StudioApp::RunExport() {
    GameManifest& m = m_export.manifest;
    m.windowWidth  = std::clamp(m.windowWidth, 320, 7680);
    m.windowHeight = std::clamp(m.windowHeight, 240, 4320);
    m_export.projectDir = fs::current_path();
#ifdef _WIN32
    m_export.playerExe = GetExecutableDir() / "LegoPlayer.exe";
#else
    m_export.playerExe = GetExecutableDir() / "LegoPlayer";
#endif

    if (m_exportScene.empty()) {
        m.startupScene = m_scenePath.empty() ? std::string(kSceneFolder) + "/main" + kSceneExtension : m_scenePath;
        m_exportResult = ExportGame(m_editWorld, CurrentSceneCamera(), m_export);
    } else {
        World scene;
        SceneCamera camera;
        m.startupScene = m_exportScene;
        m_exportResult = GameExportResult{};
        if (LoadSceneFile(m_exportScene, scene, camera)) m_exportResult = ExportGame(scene, camera, m_export);
        else m_exportResult.error = "Could not load " + m_exportScene + " (see the Output panel).";
    }

    for (const std::string& w : m_exportResult.warnings) Logger::Warn("[Export] " + w);
    if (m_exportResult.ok) {
        Logger::Info("[Export] " + PathToUtf8(m_exportResult.gameExe) + ": " + std::to_string(m_exportResult.fileCount) +
                     " files, " + FormatFileSize(m_exportResult.totalBytes) + " total");
    } else {
        Logger::Error("[Export] " + m_exportResult.error);
    }
}

} // namespace lego
