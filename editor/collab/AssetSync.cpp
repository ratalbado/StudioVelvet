#include "editor/collab/AssetSync.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <set>
#include <utility>
#include <vector>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/project/Project.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr const char* kSyncedFolders[] = {Project::kSceneFolder, "scripts", "assets"};

bool HashFile(const fs::path& path, Sha256Hash& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    Sha256 sha;
    std::vector<char> buffer(256 * 1024);
    while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0) {
        sha.Add(buffer.data(), static_cast<size_t>(in.gcount()));
    }
    if (in.bad()) return false;
    out = sha.Finish();
    return true;
}

} // namespace

bool IsSyncedPath(const std::string& path) {
    std::string s = path;
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s.find('\\') != std::string::npos || s.find("/.") != std::string::npos) return false; // Hidden files
    if (std::none_of(std::begin(kSyncedFolders), std::end(kSyncedFolders), [&](const char* f) { return s.starts_with(std::string(f) + "/"); })) return false;
    for (const char* extension : {".exe", ".dll", ".com", ".scr", ".pif", ".msi", ".msix", ".bat", ".cmd", ".ps1", ".vbs", ".vbe", ".js", ".jse",
                                  ".wsf", ".hta", ".lnk", ".url", ".jar", ".reg", ".cpl", ".sys", ".tmp"}) {
        if (s.ends_with(extension)) return false;
    }
    return true;
}

Sha256Hash HashBytes(const std::string& data) {
    Sha256 sha;
    sha.Add(data);
    return sha.Finish();
}

bool MoveToReplaced(const fs::path& root, const std::string& path) {
    const auto from = ResolveInside(root, path);
    const auto to = ResolveInside(root, std::string(Project::kAutosaveFolder) + "/replaced/" + path);
    std::error_code ec;
    if (!from || !to) return false;
    if (!fs::exists(*from, ec)) return true;
    fs::create_directories(to->parent_path(), ec);
    return RenameFile(*from, *to);
}

bool WriteReceivedFile(const fs::path& root, const std::string& path, const std::string& data) {
    const auto target = ResolveInside(root, path);
    const auto backup = ResolveInside(root, std::string(Project::kAutosaveFolder) + "/replaced/" + path);
    if (!IsSyncedPath(path) || !target || !backup) return false;
    std::error_code ec;
    if (fs::exists(*target, ec)) {
        fs::create_directories(backup->parent_path(), ec);
        std::string old; // Never replace a version that could not be kept
        if (!ReadFile(*target, old) || !WriteFileAtomic(*backup, old)) return false;
    }
    return WriteFileAtomic(*target, data);
}

void AssetScanner::Start(const fs::path& root) {
    Stop();
    m_stop = false;
    m_result.reset();
    m_thread = std::thread(&AssetScanner::Run, this, root);
}

void AssetScanner::Stop() {
    if (!m_thread.joinable()) return;
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void AssetScanner::ScanNow() {
    {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_result.reset();
    }
    m_wake.notify_all();
}

std::optional<AssetManifest> AssetScanner::TakeResult() {
    std::lock_guard lock(m_mutex);
    return std::exchange(m_result, std::nullopt);
}

void AssetScanner::Run(fs::path root) {
    struct Cached { fs::file_time_type time; AssetInfo info; };
    std::map<std::string, Cached> cache;
    std::set<std::string> tooLarge;

    std::unique_lock lock(m_mutex);
    while (!m_stop) {
        const uint64_t generation = m_generation;
        lock.unlock();

        AssetManifest found;
        for (const char* folder : kSyncedFolders) {
            std::error_code ec;
            fs::recursive_directory_iterator it(root / folder, fs::directory_options::skip_permission_denied, ec);
            for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::error_code fileError;
                if (!it->is_regular_file(fileError)) continue;
                const std::string path = PathToUtf8(it->path().lexically_relative(root));
                if (!IsSyncedPath(path)) continue;
                AssetInfo info;
                info.size = it->file_size(fileError);
                const auto time = it->last_write_time(fileError);
                if (fileError) continue;
                if (info.size > kMaxSyncedFile) {
                    if (tooLarge.insert(path).second) Logger::Warn("Not sent to teammates, larger than 256 MB: " + path);
                    continue;
                }
                const auto cached = cache.find(path);
                if (cached != cache.end() && cached->second.time == time && cached->second.info.size == info.size) {
                    info = cached->second.info;
                } else if (HashFile(it->path(), info.hash)) {
                    cache[path] = Cached{time, info};
                } else {
                    continue; // Being written right now. The next scan gets it.
                }
                found[path] = info;
            }
        }

        lock.lock();
        if (generation != m_generation) continue; // A file was written meanwhile
        m_result = std::move(found);
        m_wake.wait_for(lock, std::chrono::seconds(2), [&] { return m_stop || generation != m_generation; });
    }
}

} // namespace velvet
