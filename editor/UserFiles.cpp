#include "editor/UserFiles.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

#include "engine/core/Json.hpp"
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

namespace lego {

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
std::vector<fs::path> RunOpenDialog(const wchar_t* title, DWORD options, const COMDLG_FILTERSPEC* filter) {
    std::vector<fs::path> picked;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        DWORD current = 0;
        dialog->GetOptions(&current);
        dialog->SetOptions(current | options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR); // Asset paths depend on the current folder
        dialog->SetTitle(title);
        if (filter) dialog->SetFileTypes(1, filter);
        IShellItemArray* items = nullptr;
        if (SUCCEEDED(dialog->Show(GetActiveWindow())) && SUCCEEDED(dialog->GetResults(&items))) {
            DWORD count = 0;
            items->GetCount(&count);
            for (DWORD i = 0; i < count; ++i) {
                IShellItem* item = nullptr;
                PWSTR path = nullptr;
                if (FAILED(items->GetItemAt(i, &item))) continue;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) picked.emplace_back(path);
                CoTaskMemFree(path);
                item->Release();
            }
            items->Release();
        }
        dialog->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return picked;
}
#else
fs::path HomeDir() {
    const char* home = std::getenv("HOME");
    return home && *home ? fs::path(home) : fs::current_path();
}
#endif

} // namespace

fs::path GetStudioConfigDir() {
#ifdef _WIN32
    if (const wchar_t* dir = _wgetenv(L"LEGO_STUDIO_CONFIG_DIR"); dir && *dir) return fs::absolute(dir);
    return KnownFolder(FOLDERID_RoamingAppData) / "LegoStudio";
#else
    if (const char* dir = std::getenv("LEGO_STUDIO_CONFIG_DIR"); dir && *dir) return fs::absolute(dir);
    return HomeDir() / ".config" / "LegoStudio";
#endif
}

fs::path GetDefaultProjectsDir() {
#ifdef _WIN32
    return KnownFolder(FOLDERID_Documents) / "LegoStudio Projects";
#else
    return HomeDir() / "LegoStudio Projects";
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
        std::error_code ec;
        p.missing = !fs::exists(PathFromUtf8(p.path) / Project::kFileName, ec);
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
    const COMDLG_FILTERSPEC filter{L"Lego Studio project (project.lego.json)", L"project.lego.json"};
    const auto picked = RunOpenDialog(L"Open Project", FOS_FILEMUSTEXIST, &filter);
    return picked.empty() ? fs::path() : picked.front();
}

std::vector<fs::path> PickFilesToImport() {
    return RunOpenDialog(L"Import Files", FOS_FILEMUSTEXIST | FOS_ALLOWMULTISELECT, nullptr);
}

void ShowInFileManager(const fs::path& folder) {
    ShellExecuteW(nullptr, L"explore", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

#else

bool HasFileDialogs() { return false; }
fs::path PickFolder(const char*) { return {}; }
fs::path PickProjectFile() { return {}; }
std::vector<fs::path> PickFilesToImport() { return {}; }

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

} // namespace lego
