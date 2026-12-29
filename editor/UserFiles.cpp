#include "editor/UserFiles.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

#include "editor/GameExporter.hpp"
#include "engine/core/Json.hpp"
#include "engine/core/Legacy.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/project/Project.hpp"

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #include <shellapi.h>
    #include <shlobj.h>
    #include <shobjidl.h>
#else
    #include <fcntl.h>
    #include <sys/file.h>
    #include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr size_t kMaxRecent = 50;

#ifdef _WIN32
fs::path KnownFolder(const KNOWNFOLDERID& id) {
    PWSTR text = nullptr;
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &text))) result = text;
    CoTaskMemFree(text);
    return result;
}

// Shared by all pickers. `options` are FOS_* flags.
std::vector<fs::path> RunDialog(const CLSID& kind, const wchar_t* title, DWORD options, const COMDLG_FILTERSPEC* filter, UINT filterCount, const wchar_t* name = nullptr) {
    std::vector<fs::path> picked;
    auto add = [&](IShellItem* item) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) picked.emplace_back(path);
        CoTaskMemFree(path);
        item->Release();
    };
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(kind, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        DWORD current = 0;
        dialog->GetOptions(&current);
        dialog->SetOptions(current | options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR); // Asset paths depend on the current folder
        dialog->SetTitle(title);
        if (filter && filterCount > 0) dialog->SetFileTypes(filterCount, filter);
        if (name) dialog->SetFileName(name);
        if (SUCCEEDED(dialog->Show(GetActiveWindow()))) {
            IFileOpenDialog* open = nullptr;
            IShellItemArray* items = nullptr;
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&open)))) {
                if (SUCCEEDED(open->GetResults(&items))) {
                    DWORD count = 0;
                    items->GetCount(&count);
                    for (DWORD i = 0; i < count; ++i) if (SUCCEEDED(items->GetItemAt(i, &item))) add(item);
                    items->Release();
                }
                open->Release();
            } else if (SUCCEEDED(dialog->GetResult(&item))) {
                add(item);
            }
        }
        dialog->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return picked;
}

std::vector<fs::path> RunOpenDialog(const wchar_t* title, DWORD options, const COMDLG_FILTERSPEC* filter, UINT filterCount = 1) {
    return RunDialog(CLSID_FileOpenDialog, title, options, filter, filter ? filterCount : 0);
}
#else
fs::path HomeDir() {
    const char* home = std::getenv("HOME");
    return home && *home ? fs::path(home) : fs::current_path();
}
#endif

} // namespace

bool CopyOldSettings(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (fs::exists(to, ec) || !fs::is_directory(from, ec)) return false;
    // Copy to a temporary name first, so a crash half way does not leave half of the settings.
    fs::path temp = to;
    temp += ".copying";
    fs::remove_all(temp, ec);
    fs::copy(from, temp, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (!ec) fs::rename(temp, to, ec);
    if (!ec) return true;
    std::error_code ignored;
    fs::remove_all(temp, ignored);
    Logger::Warn("Could not take over the settings of the older version: " + ec.message());
    return false;
}

fs::path GetStudioConfigDir() {
    static const fs::path dir = [] {
#ifdef _WIN32
        if (const wchar_t* set = _wgetenv(L"VELVET_CONFIG_DIR"); set && *set) return fs::absolute(set);
        const fs::path parent = KnownFolder(FOLDERID_RoamingAppData);
#else
        if (const char* set = std::getenv("VELVET_CONFIG_DIR"); set && *set) return fs::absolute(set);
        const fs::path parent = HomeDir() / ".config";
#endif
        // First start after the rename: bring settings, recent projects, shortcuts and themes along.
        if (CopyOldSettings(parent / legacy::kSettingsFolder, parent / "StudioVelvet"))
            Logger::Info("Copied your settings and recent projects from the older version.");
        return parent / "StudioVelvet";
    }();
    return dir;
}

fs::path GetDefaultProjectsDir() {
#ifdef _WIN32
    return KnownFolder(FOLDERID_Documents) / "StudioVelvet Projects";
#else
    return HomeDir() / "StudioVelvet Projects";
#endif
}

// -----------------------------------------------------------------------------
// Recent projects
// -----------------------------------------------------------------------------

void RecentProjects::Load() {
    m_items.clear();
    std::string text;
    if (!ReadFile(GetStudioConfigDir() / "recent.json", text)) return; // First start
    JsonValue root;
    JsonParser parser(text);
    const JsonValue* list = parser.Parse(root) ? root.Get("projects") : nullptr;
    if (!list) { Logger::Warn("The recent projects list was damaged, so it starts empty."); return; }
    for (const JsonValue& entry : list->arr) {
        RecentProject p;
        if (auto* j = entry.Get("path")) p.path = j->AsStr("");
        if (auto* j = entry.Get("name")) p.name = j->AsStr("");
        if (auto* j = entry.Get("lastOpened")) p.lastOpened = j->AsStr("");
        const std::string fileName = Project::FileNameIn(PathFromUtf8(p.path));
        p.missing = fileName.empty();
        if (!p.missing) {
            std::string cfgText;
            JsonValue cfgRoot;
            if (ReadFile(PathFromUtf8(p.path) / fileName, cfgText) && JsonParser(cfgText).Parse(cfgRoot)) {
                const auto* repo = cfgRoot.Get("CloudRepo");
                const auto* code = cfgRoot.Get("CloudRoomCode");
                p.isCloud = repo && !repo->AsStr("").empty() && code && !code->AsStr("").empty();
            }
        }
        if (!p.path.empty() && m_items.size() < kMaxRecent) m_items.push_back(std::move(p));
    }
}

void RecentProjects::Add(const fs::path& folder, const std::string& name) {
    Load(); // Another Studio window may have changed the list
    const std::string path = PathToUtf8(folder);
    std::erase_if(m_items, [&](const RecentProject& p) { return p.path == path; });
    m_items.insert(m_items.begin(), RecentProject{path, name, UtcTimestamp(), false});
    if (m_items.size() > kMaxRecent) m_items.resize(kMaxRecent);
    Save();
}

void RecentProjects::Remove(const std::string& path) {
    Load();
    std::erase_if(m_items, [&](const RecentProject& p) { return p.path == path; });
    Save();
}

void RecentProjects::Save() const {
    std::ostringstream os;
    os << "{\n  \"projects\": [";
    for (size_t i = 0; i < m_items.size(); ++i) {
        const RecentProject& p = m_items[i];
        os << (i ? ",\n    " : "\n    ") << "{ \"path\": " << JsonEscape(p.path) << ", \"name\": " << JsonEscape(p.name)
           << ", \"lastOpened\": " << JsonEscape(p.lastOpened) << " }";
    }
    os << "\n  ]\n}\n";
    std::error_code ec;
    fs::create_directories(GetStudioConfigDir(), ec);
    if (!WriteFileAtomic(GetStudioConfigDir() / "recent.json", os.str())) Logger::Warn("Could not save the recent projects list.");
}

// -----------------------------------------------------------------------------
// Project lock
// -----------------------------------------------------------------------------

bool ProjectLock::Acquire(const fs::path& projectRoot) {
    Release();
    const fs::path file = projectRoot / Project::kAutosaveFolder / "studio.lock";
#ifdef _WIN32
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED;
    m_handle = reinterpret_cast<intptr_t>(h);
#else
    const int fd = open(file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (fd < 0) return true; // e.g. a read-only folder; nothing to protect
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) { close(fd); return false; }
    m_handle = fd;
#endif
    return true;
}

void ProjectLock::Release() {
    if (m_handle == -1) return;
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(m_handle));
#else
    close(static_cast<int>(m_handle));
#endif
    m_handle = -1;
}

// -----------------------------------------------------------------------------
// Pickers
// -----------------------------------------------------------------------------

#ifdef _WIN32

bool HasFileDialogs() { return true; }

fs::path PickFolder(const char* title) {
    const auto picked = RunOpenDialog(PathFromUtf8(title).c_str(), FOS_PICKFOLDERS, nullptr);
    return picked.empty() ? fs::path() : picked.front();
}

fs::path PickProjectFile() {
    const COMDLG_FILTERSPEC filter{L"StudioVelvet project", L"project.velvet.json;project.lego.json"};
    const auto picked = RunOpenDialog(L"Open Project", FOS_FILEMUSTEXIST, &filter);
    return picked.empty() ? fs::path() : picked.front();
}

std::vector<fs::path> PickFilesToImport() {
    const COMDLG_FILTERSPEC filters[] = {
        {L"Game Assets (Audio, Models, VFX, Scripts, Images)", L"*.wav;*.mp3;*.ogg;*.flac;*.glb;*.gltf;*.vfx.json;*.lua;*.luau;*.png;*.jpg;*.jpeg;*.rml;*.rcss;*.vert;*.frag;*.glsl"},
        {L"Audio / SFX (*.wav, *.mp3, *.ogg, *.flac)", L"*.wav;*.mp3;*.ogg;*.flac"},
        {L"3D Models (*.glb, *.gltf)", L"*.glb;*.gltf"},
        {L"All Files (*.*)", L"*.*"}
    };
    return RunOpenDialog(L"Import Assets", FOS_FILEMUSTEXIST | FOS_ALLOWMULTISELECT, filters, 4);
}

std::vector<fs::path> PickAudioFilesToImport() {
    const COMDLG_FILTERSPEC filters[] = {
        {L"Audio / SFX (*.wav, *.mp3, *.ogg, *.flac)", L"*.wav;*.mp3;*.ogg;*.flac"},
        {L"All Files (*.*)", L"*.*"}
    };
    return RunOpenDialog(L"Import SFX / Audio", FOS_FILEMUSTEXIST | FOS_ALLOWMULTISELECT, filters, 2);
}

fs::path PickAssetFile(AssetKind kind) {
    const wchar_t* title = L"Import Asset";
    const wchar_t* label = L"All Files (*.*)";
    const wchar_t* pattern = L"*.*";
    switch (kind) {
        case AssetKind::Audio:     title = L"Import Audio / SFX"; label = L"Audio (*.wav, *.mp3, *.ogg, *.flac)"; pattern = L"*.wav;*.mp3;*.ogg;*.flac"; break;
        case AssetKind::Model:     title = L"Import 3D Model";    label = L"3D Models (*.glb, *.gltf)";           pattern = L"*.glb;*.gltf"; break;
        case AssetKind::VfxPreset: title = L"Import VFX Preset";  label = L"VFX Presets (*.vfx.json)";             pattern = L"*.vfx.json"; break;
        case AssetKind::Ui:        title = L"Import UI Document"; label = L"RmlUi (*.rml, *.rcss)";                pattern = L"*.rml;*.rcss"; break;
        case AssetKind::Shader:    title = L"Import Shader";      label = L"GLSL Shaders (*.vert, *.frag, *.glsl)";pattern = L"*.vert;*.frag;*.glsl"; break;
        case AssetKind::Script:    title = L"Import Script";      label = L"Luau Scripts (*.lua, *.luau)";         pattern = L"*.lua;*.luau"; break;
        case AssetKind::Texture:   title = L"Import Texture";     label = L"Images (*.png, *.jpg, *.jpeg, *.tga)"; pattern = L"*.png;*.jpg;*.jpeg;*.tga;*.bmp"; break;
    }
    const COMDLG_FILTERSPEC filters[] = { {label, pattern}, {L"All Files (*.*)", L"*.*"} };
    const auto picked = RunOpenDialog(title, FOS_FILEMUSTEXIST, filters, 2);
    return picked.empty() ? fs::path() : picked.front();
}

namespace {
fs::path PickOne(const wchar_t* title, const wchar_t* kind, const wchar_t* pattern) {
    const COMDLG_FILTERSPEC filter{kind, pattern};
    const auto picked = RunOpenDialog(title, FOS_FILEMUSTEXIST, &filter, 1);
    return picked.empty() ? fs::path() : picked.front();
}
} // namespace

fs::path PickPictureFile() { return PickOne(L"Choose a Background", L"GIFs and pictures", L"*.gif;*.png;*.jpg;*.jpeg"); }
fs::path PickFontFile() { return PickOne(L"Choose a Font", L"Fonts", L"*.ttf;*.otf"); }
fs::path PickThemeFile() { return PickOne(L"Open Theme", L"Studio themes", L"*.theme.json"); }

fs::path PickThemeSaveFile(const std::string& name) {
    const COMDLG_FILTERSPEC filter{L"Studio themes", L"*.theme.json"};
    const auto picked = RunDialog(CLSID_FileSaveDialog, L"Save Theme", FOS_OVERWRITEPROMPT, &filter, 1, PathFromUtf8(MakeSafeFileName(name) + ".theme.json").c_str());
    if (picked.empty()) return {};
    fs::path file = picked.front();
    if (!PathToUtf8(file).ends_with(".theme.json")) file += ".theme.json";
    return file;
}

void ShowInFileManager(const fs::path& folder) {
    ShellExecuteW(nullptr, L"explore", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

#else

bool HasFileDialogs() { return false; }
fs::path PickFolder(const char*) { return {}; }
fs::path PickProjectFile() { return {}; }
std::vector<fs::path> PickFilesToImport() { return {}; }
std::vector<fs::path> PickAudioFilesToImport() { return {}; }
fs::path PickAssetFile(AssetKind) { return {}; }
fs::path PickPictureFile() { return {}; }
fs::path PickFontFile() { return {}; }
fs::path PickThemeFile() { return {}; }
fs::path PickThemeSaveFile(const std::string&) { return {}; }

void ShowInFileManager(const fs::path& folder) {
    std::string quoted = "'";
    for (char c : folder.string()) quoted += (c == '\'') ? std::string("'\\''") : std::string(1, c);
#ifdef __APPLE__
    const std::string command = "open " + quoted + "' &";
#else
    const std::string command = "xdg-open " + quoted + "' &";
#endif
    if (std::system(command.c_str()) != 0) Logger::Warn("Could not open the folder.");
}

#endif

} // namespace velvet
