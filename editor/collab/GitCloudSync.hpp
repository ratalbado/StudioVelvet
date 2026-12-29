#pragma once

// GitHub-backed Always-On Cloud Team Create sync backend.
// Keeps a StudioVelvet project folder synchronized with a Git remote (GitHub HTTPS/SSH or local bare repo)
// so any collaborator can open, edit, save, and hand off hosting even when everyone else is offline.

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace velvet {

enum class CloudTaskKind { None, Enable, Clone, Pull, Push };

struct CloudSyncResult {
    CloudTaskKind kind = CloudTaskKind::None;
    bool ok = false;
    bool updated = false;        // Pull: remote had newer commits applied
    bool pushed = false;         // Push: new commit was pushed
    std::string backupBranch;    // Pull: non-empty if uncommitted offline edits were saved on a branch
    std::filesystem::path folder;// Clone: opened/cloned project folder
    std::string error;
};

class GitCloudSync {
public:
    static bool IsGitAvailable(std::string* versionOut = nullptr);
    static std::string SanitizeRepoUrl(const std::string& input);
    static std::string RepoFolderName(const std::string& repoUrl);
    static std::string Base64Encode(std::string_view input);
    static bool EnsureGitIgnore(const std::filesystem::path& root);

    static bool EnableAndInitialPush(
        const std::filesystem::path& root,
        const std::string& repoUrl,
        const std::string& branch,
        const std::string& authorName,
        const std::string& token,
        std::string& error
    );

    static bool CloneOrOpen(
        const std::string& repoUrl,
        const std::filesystem::path& destParent,
        const std::string& branch,
        const std::string& token,
        std::filesystem::path& outFolder,
        std::string& error
    );

    static bool PullLatest(
        const std::filesystem::path& root,
        const std::string& branch,
        const std::string& authorName,
        const std::string& token,
        bool& outUpdated,
        std::string& outBackupBranch,
        std::string& error
    );

    static bool PushAuthoritative(
        const std::filesystem::path& root,
        const std::string& branch,
        const std::string& authorName,
        const std::string& commitMessage,
        const std::string& token,
        bool& outPushed,
        std::string& error
    );
};

// Runs GitCloudSync tasks off the UI thread so Studio stays responsive during network I/O.
class CloudSyncWorker {
public:
    CloudSyncWorker();
    ~CloudSyncWorker();

    CloudSyncWorker(const CloudSyncWorker&) = delete;
    CloudSyncWorker& operator=(const CloudSyncWorker&) = delete;

    void EnqueueEnable(std::filesystem::path root, std::string repoUrl, std::string branch, std::string authorName, std::string token);
    void EnqueueClone(std::string repoUrl, std::filesystem::path destParent, std::string branch, std::string token);
    void EnqueuePull(std::filesystem::path root, std::string branch, std::string authorName, std::string token);
    void EnqueuePush(std::filesystem::path root, std::string branch, std::string authorName, std::string commitMessage, std::string token);

    bool IsBusy() const;
    std::string StatusText() const;
    bool TakeFinished(CloudSyncResult& out);
    void Shutdown();

private:
    struct Task {
        CloudTaskKind kind = CloudTaskKind::None;
        std::filesystem::path path;
        std::string repoUrl;
        std::string branch;
        std::string authorName;
        std::string commitMessage;
        std::string token;
    };

    void Enqueue(Task task, std::string status);
    void Run();

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    bool m_active = false;
    std::string m_status;
    std::optional<Task> m_pending;
    std::optional<CloudSyncResult> m_finished;
    std::thread m_thread;
};

} // namespace velvet
