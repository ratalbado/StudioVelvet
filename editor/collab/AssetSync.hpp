#pragma once

// Keeps track of a project's files (scenes, scripts, assets) by content, and receives new ones.

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "editor/collab/Sha256.hpp"

namespace velvet {

struct AssetInfo {
    Sha256Hash hash{};
    uint64_t size = 0;
    bool operator==(const AssetInfo&) const = default;
};
using AssetManifest = std::map<std::string, AssetInfo>; // By project-relative path

constexpr uint64_t kMaxSyncedFile = 256ull * 1024 * 1024;

// Only files below scenes/, scripts/ and assets/, never programs. Checked for our own files and for
// every path a teammate sends.
bool IsSyncedPath(const std::string& path);
Sha256Hash HashBytes(const std::string& data);

// Writes a file from a teammate. The version it replaces is kept in .autosave/replaced/.
bool WriteReceivedFile(const std::filesystem::path& root, const std::string& path, const std::string& data);
bool MoveToReplaced(const std::filesystem::path& root, const std::string& path);

// Looks for new and changed files on a background thread, so large models never stall Studio.
class AssetScanner {
public:
    ~AssetScanner() { Stop(); }
    void Start(const std::filesystem::path& root);
    void Stop();

    void ScanNow(); // Also throws away a scan that is running: call after writing a file
    std::optional<AssetManifest> TakeResult(); // Each finished scan once

private:
    void Run(std::filesystem::path root);

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    uint64_t m_generation = 0;
    std::optional<AssetManifest> m_result;
};

} // namespace velvet
