#include "editor/collab/GitCloudSync.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/project/Project.hpp"

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#else
    #include <fcntl.h>
    #include <signal.h>
    #include <sys/wait.h>
    #include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr int kShortTimeoutMs = 30000;
constexpr int kLongTimeoutMs  = 60000;

std::string Trim(std::string s) {
    const auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string CleanAuthor(const std::string& name) {
    std::string out = Trim(name);
    std::erase_if(out, [](char c) { return static_cast<unsigned char>(c) < 32 || c == '"' || c == '\''; });
    return out.empty() ? "StudioVelvetUser" : out;
}

std::string AuthorEmail(const std::string& name) {
    std::string slug;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u)) slug.push_back(static_cast<char>(std::tolower(u)));
        else if (c == ' ' || c == '-' || c == '_') slug.push_back('-');
    }
    if (slug.empty()) slug = "creator";
    return slug + "@studiovelvet.local";
}

std::string RedactSecrets(std::string text, const std::string& token) {
    if (!token.empty()) {
        const std::string encoded = GitCloudSync::Base64Encode("x-access-token:" + token);
        for (const std::string& secret : {token, encoded}) {
            if (secret.empty()) continue;
            size_t pos = 0;
            while ((pos = text.find(secret, pos)) != std::string::npos) {
                text.replace(pos, secret.size(), "***");
                pos += 3;
            }
        }
    }
    size_t auth = 0;
    while ((auth = text.find("Authorization:", auth)) != std::string::npos) {
        size_t end = text.find_first_of("\r\n\"", auth);
        if (end == std::string::npos) end = text.size();
        text.replace(auth, end - auth, "Authorization: ***");
        auth += 18;
    }
    return text;
}

std::string BackupTimestamp() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &utc);
    return buf;
}

struct CmdResult {
    bool launched = false;
    bool timedOut = false;
    int exitCode = -1;
    std::string output;
};

#ifdef _WIN32
std::wstring QuoteWinArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out;
    out.push_back(L'"');
    for (size_t i = 0; ; ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++i; ++backslashes; }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

std::wstring ToWideUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring(s.begin(), s.end());
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

CmdResult RunGitProcess(const fs::path& cwd, const std::vector<std::string>& args, int timeoutMs) {
    CmdResult res;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) return res;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmd = L"git";
    for (const std::string& a : args) {
        cmd.push_back(L' ');
        cmd += QuoteWinArg(ToWideUtf8(a));
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    const std::wstring cwdW = cwd.empty() ? std::wstring() : cwd.wstring();
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    const BOOL ok = CreateProcessW(
        nullptr,
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        cwdW.empty() ? nullptr : cwdW.c_str(),
        &si,
        &pi
    );
    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        return res;
    }

    res.launched = true;
    const auto start = std::chrono::steady_clock::now();
    char buf[4096];
    auto drain = [&]() {
        DWORD avail = 0;
        while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD readBytes = 0;
            const DWORD toRead = std::min<DWORD>(avail, sizeof(buf));
            if (!::ReadFile(readPipe, buf, toRead, &readBytes, nullptr) || readBytes == 0) break;
            if (res.output.size() < 256 * 1024) res.output.append(buf, readBytes);
        }
    };

    bool running = true;
    while (running) {
        drain();
        const DWORD w = WaitForSingleObject(pi.hProcess, 15);
        if (w == WAIT_OBJECT_0) {
            running = false;
            drain();
        } else {
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsedMs >= timeoutMs) {
                res.timedOut = true;
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 2000);
                drain();
                running = false;
            }
        }
    }

    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    res.exitCode = static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(readPipe);
    return res;
}
#else
CmdResult RunGitProcess(const fs::path& cwd, const std::vector<std::string>& args, int timeoutMs) {
    CmdResult res;
    int fds[2];
    if (pipe(fds) != 0) return res;
    const pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]); close(fds[1]);
        return res;
    }
    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[0]); close(fds[1]);
        if (!cwd.empty()) {
            if (chdir(cwd.c_str()) != 0) _exit(127);
        }
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>("git"));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp("git", argv.data());
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    res.launched = true;
    const auto start = std::chrono::steady_clock::now();
    char buf[4096];
    int status = 0;
    for (;;) {
        ssize_t n;
        while ((n = read(fds[0], buf, sizeof(buf))) > 0) {
            if (res.output.size() < 256 * 1024) res.output.append(buf, static_cast<size_t>(n));
        }
        const pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            while ((n = read(fds[0], buf, sizeof(buf))) > 0) {
                if (res.output.size() < 256 * 1024) res.output.append(buf, static_cast<size_t>(n));
            }
            break;
        }
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsedMs >= timeoutMs) {
            res.timedOut = true;
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    close(fds[0]);
    res.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return res;
}
#endif

CmdResult RunGit(const fs::path& cwd, const std::vector<std::string>& args,
                 const std::string& token = {}, const std::string& authorName = {},
                 int timeoutMs = kShortTimeoutMs) {
    std::vector<std::string> full;
    full.reserve(args.size() + 8);
    if (!token.empty()) {
        full.push_back("-c");
        full.push_back("credential.helper=");
        full.push_back("-c");
        full.push_back("http.extraHeader=Authorization: Basic " + GitCloudSync::Base64Encode("x-access-token:" + token));
    }
    if (!authorName.empty()) {
        const std::string clean = CleanAuthor(authorName);
        full.push_back("-c");
        full.push_back("user.name=" + clean);
        full.push_back("-c");
        full.push_back("user.email=" + AuthorEmail(clean));
    }
    full.insert(full.end(), args.begin(), args.end());
    CmdResult res = RunGitProcess(cwd, full, timeoutMs);
    res.output = RedactSecrets(res.output, token);
    return res;
}

std::string DescribeGitError(const std::string& step, const CmdResult& r) {
    if (!r.launched) return "Git is not installed or not in PATH.";
    if (r.timedOut) return step + " timed out.";
    const std::string detail = Trim(r.output);
    return detail.empty() ? (step + " failed (exit " + std::to_string(r.exitCode) + ").") : (step + ": " + detail);
}

bool HasRemoteBranch(const fs::path& root, const std::string& branch, const std::string& token) {
    const CmdResult r = RunGit(root, {"rev-parse", "--verify", "refs/remotes/origin/" + branch}, token);
    return r.launched && r.exitCode == 0;
}

} // namespace

std::string GitCloudSync::Base64Encode(std::string_view input) {
    static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((input.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= input.size()) {
        const uint32_t v = (static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16) |
                           (static_cast<uint32_t>(static_cast<unsigned char>(input[i + 1])) << 8) |
                           static_cast<uint32_t>(static_cast<unsigned char>(input[i + 2]));
        out.push_back(kTable[(v >> 18) & 63]);
        out.push_back(kTable[(v >> 12) & 63]);
        out.push_back(kTable[(v >> 6) & 63]);
        out.push_back(kTable[v & 63]);
        i += 3;
    }
    if (i < input.size()) {
        const uint32_t a = static_cast<unsigned char>(input[i]);
        const uint32_t b = (i + 1 < input.size()) ? static_cast<unsigned char>(input[i + 1]) : 0u;
        const uint32_t v = (a << 16) | (b << 8);
        out.push_back(kTable[(v >> 18) & 63]);
        out.push_back(kTable[(v >> 12) & 63]);
        out.push_back((i + 1 < input.size()) ? kTable[(v >> 6) & 63] : '=');
        out.push_back('=');
    }
    return out;
}

bool GitCloudSync::IsGitAvailable(std::string* versionOut) {
    const CmdResult r = RunGitProcess({}, {"--version"}, 5000);
    if (!r.launched || r.exitCode != 0) return false;
    if (versionOut) *versionOut = Trim(r.output);
    return true;
}

std::string GitCloudSync::SanitizeRepoUrl(const std::string& input) {
    std::string url = Trim(input);
    while (url.size() > 1 && (url.back() == '/' || url.back() == '\\')) url.pop_back();
    if (url.starts_with("github.com/")) url = "https://" + url;
    return url;
}

std::string GitCloudSync::RepoFolderName(const std::string& repoUrl) {
    std::string s = SanitizeRepoUrl(repoUrl);
    if (s.ends_with(".git")) s.resize(s.size() - 4);
    const size_t slash = s.find_last_of("/\\:");
    std::string name = (slash == std::string::npos) ? s : s.substr(slash + 1);
    std::string clean;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-' || c == '_' || c == '.') clean.push_back(c);
        else clean.push_back('_');
    }
    return clean.empty() ? "CloudProject" : clean;
}

bool GitCloudSync::EnsureGitIgnore(const fs::path& root) {
    static constexpr const char* kEntries[] = {
        ".autosave/",
        "exports/",
        ".velvet.lock",
        "*.tmp",
        "*.log",
        "*.exe",
        "*.dll"
    };
    const fs::path ignorePath = root / ".gitignore";
    std::string existing;
    ReadFile(ignorePath, existing);
    bool changed = false;
    for (const char* entry : kEntries) {
        if (existing.find(entry) == std::string::npos) {
            if (!existing.empty() && existing.back() != '\n') existing.push_back('\n');
            existing += entry;
            existing.push_back('\n');
            changed = true;
        }
    }
    if (!changed && fs::exists(ignorePath)) return true;
    return WriteFileAtomic(ignorePath, existing);
}

bool GitCloudSync::EnableAndInitialPush(
    const fs::path& root,
    const std::string& repoUrlIn,
    const std::string& branchIn,
    const std::string& authorName,
    const std::string& token,
    std::string& error
) {
    const std::string repoUrl = SanitizeRepoUrl(repoUrlIn);
    const std::string branch = branchIn.empty() ? "main" : Trim(branchIn);
    if (repoUrl.empty()) { error = "Enter a GitHub repository URL."; return false; }
    if (!IsGitAvailable()) { error = "Git is not installed or not in PATH."; return false; }
    if (!EnsureGitIgnore(root)) { error = "Could not write .gitignore."; return false; }

    std::error_code ec;
    if (!fs::exists(root / ".git", ec)) {
        CmdResult init = RunGit(root, {"init", "-b", branch});
        if (!init.launched || init.exitCode != 0) {
            init = RunGit(root, {"init"});
            if (!init.launched || init.exitCode != 0) { error = DescribeGitError("git init", init); return false; }
            RunGit(root, {"checkout", "-B", branch});
        }
    }

    const CmdResult checkRemote = RunGit(root, {"remote", "get-url", "origin"});
    if (checkRemote.launched && checkRemote.exitCode == 0) {
        const CmdResult setUrl = RunGit(root, {"remote", "set-url", "origin", repoUrl});
        if (!setUrl.launched || setUrl.exitCode != 0) { error = DescribeGitError("git remote set-url", setUrl); return false; }
    } else {
        const CmdResult add = RunGit(root, {"remote", "add", "origin", repoUrl});
        if (!add.launched || add.exitCode != 0) { error = DescribeGitError("git remote add", add); return false; }
    }

    const CmdResult addAll = RunGit(root, {"add", "-A"});
    if (!addAll.launched || addAll.exitCode != 0) { error = DescribeGitError("git add", addAll); return false; }

    const CmdResult diff = RunGit(root, {"diff", "--cached", "--quiet"});
    if (diff.exitCode != 0) {
        const CmdResult commit = RunGit(root, {"commit", "-m", "Enable Cloud Team Create"}, {}, authorName);
        if (!commit.launched || commit.exitCode != 0) { error = DescribeGitError("git commit", commit); return false; }
    }

    // Handle pre-initialized remotes (e.g., GitHub README/license) without losing project files
    RunGit(root, {"fetch", "origin", branch}, token, {}, kLongTimeoutMs);
    if (HasRemoteBranch(root, branch, token)) {
        const CmdResult merge = RunGit(root, {"merge", "--allow-unrelated-histories", "-X", "ours", "--no-edit", "origin/" + branch},
                                       token, authorName, kLongTimeoutMs);
        if (!merge.launched || merge.exitCode != 0) {
            error = DescribeGitError("git merge", merge);
            return false;
        }
    }

    const CmdResult push = RunGit(root, {"push", "-u", "origin", "HEAD:" + branch}, token, authorName, kLongTimeoutMs);
    if (!push.launched || push.exitCode != 0) {
        error = DescribeGitError("git push", push);
        return false;
    }
    return true;
}

bool GitCloudSync::CloneOrOpen(
    const std::string& repoUrlIn,
    const fs::path& destParent,
    const std::string& branchIn,
    const std::string& token,
    fs::path& outFolder,
    std::string& error
) {
    const std::string repoUrl = SanitizeRepoUrl(repoUrlIn);
    const std::string branch = branchIn.empty() ? "main" : Trim(branchIn);
    if (repoUrl.empty()) { error = "Enter a GitHub repository URL."; return false; }
    if (!IsGitAvailable()) { error = "Git is not installed or not in PATH."; return false; }

    std::error_code ec;
    fs::create_directories(destParent, ec);
    const fs::path dest = destParent / RepoFolderName(repoUrl);

    if (fs::exists(dest / ".git", ec)) {
        bool updated = false;
        std::string backup;
        if (!PullLatest(dest, branch, "StudioVelvetUser", token, updated, backup, error)) return false;
        if (Project::FileNameIn(dest).empty()) {
            error = "The cloned repository does not contain a project.velvet.json file.";
            return false;
        }
        outFolder = dest;
        return true;
    }

    CmdResult clone = RunGit(destParent, {"clone", "--branch", branch, "--single-branch", repoUrl, PathToUtf8(dest)},
                             token, {}, kLongTimeoutMs);
    if (!clone.launched || clone.exitCode != 0) {
        fs::remove_all(dest, ec);
        clone = RunGit(destParent, {"clone", repoUrl, PathToUtf8(dest)}, token, {}, kLongTimeoutMs);
        if (!clone.launched || clone.exitCode != 0) {
            error = DescribeGitError("git clone", clone);
            return false;
        }
    }

    if (Project::FileNameIn(dest).empty()) {
        error = "The cloned repository does not contain a project.velvet.json file.";
        return false;
    }
    outFolder = dest;
    return true;
}

bool GitCloudSync::PullLatest(
    const fs::path& root,
    const std::string& branchIn,
    const std::string& authorName,
    const std::string& token,
    bool& outUpdated,
    std::string& outBackupBranch,
    std::string& error
) {
    outUpdated = false;
    outBackupBranch.clear();
    const std::string branch = branchIn.empty() ? "main" : Trim(branchIn);
    if (!IsGitAvailable()) { error = "Git is not installed or not in PATH."; return false; }

    const CmdResult fetch = RunGit(root, {"fetch", "origin", branch}, token, {}, kShortTimeoutMs);
    if (!fetch.launched) { error = DescribeGitError("git fetch", fetch); return false; }
    if (fetch.exitCode != 0) {
        if (fetch.output.find("couldn't find remote ref") != std::string::npos ||
            fetch.output.find("does not appear to be a git repository") == std::string::npos &&
            fetch.output.find("Repository not found") == std::string::npos &&
            !HasRemoteBranch(root, branch, token) &&
            fetch.output.find("find remote ref") != std::string::npos) {
            return true; // Remote branch not pushed yet
        }
        error = DescribeGitError("git fetch", fetch);
        return false;
    }

    if (!HasRemoteBranch(root, branch, token)) return true;

    const CmdResult status = RunGit(root, {"status", "--porcelain"});
    const bool dirty = status.launched && status.exitCode == 0 && !Trim(status.output).empty();
    if (dirty) {
        const std::string backupName = "offline-backup-" + BackupTimestamp();
        RunGit(root, {"checkout", "-B", backupName});
        RunGit(root, {"add", "-A"});
        RunGit(root, {"commit", "-m", "Backup of offline edits before Cloud pull"}, {}, authorName);
        outBackupBranch = backupName;
    } else {
        const CmdResult localHead = RunGit(root, {"rev-parse", "HEAD"});
        const CmdResult remoteHead = RunGit(root, {"rev-parse", "refs/remotes/origin/" + branch});
        if (localHead.exitCode == 0 && remoteHead.exitCode == 0 &&
            Trim(localHead.output) == Trim(remoteHead.output)) {
            return true;
        }
    }

    const CmdResult checkout = RunGit(root, {"checkout", "-B", branch, "refs/remotes/origin/" + branch});
    if (!checkout.launched || checkout.exitCode != 0) {
        error = DescribeGitError("git checkout", checkout);
        return false;
    }
    outUpdated = true;
    return true;
}

bool GitCloudSync::PushAuthoritative(
    const fs::path& root,
    const std::string& branchIn,
    const std::string& authorName,
    const std::string& commitMessage,
    const std::string& token,
    bool& outPushed,
    std::string& error
) {
    outPushed = false;
    const std::string branch = branchIn.empty() ? "main" : Trim(branchIn);
    if (!IsGitAvailable()) { error = "Git is not installed or not in PATH."; return false; }
    EnsureGitIgnore(root);

    const std::string msg = Trim(commitMessage).empty() ? "Cloud Team Create auto-save" : Trim(commitMessage);

    for (int attempt = 0; attempt < 2; ++attempt) {
        // Non-fatal fetch: empty remote has no refs yet
        RunGit(root, {"fetch", "origin", branch}, token, {}, kShortTimeoutMs);
        if (HasRemoteBranch(root, branch, token)) {
            // Preserve 100% of the live authoritative working tree while advancing HEAD to remote tip
            const CmdResult reset = RunGit(root, {"reset", "--soft", "refs/remotes/origin/" + branch});
            if (!reset.launched || reset.exitCode != 0) {
                error = DescribeGitError("git reset --soft", reset);
                return false;
            }
        }

        const CmdResult addAll = RunGit(root, {"add", "-A"});
        if (!addAll.launched || addAll.exitCode != 0) {
            error = DescribeGitError("git add", addAll);
            return false;
        }

        const CmdResult diff = RunGit(root, {"diff", "--cached", "--quiet"});
        if (diff.launched && diff.exitCode == 0) {
            outPushed = false;
            return true; // Already identical to remote tip
        }

        const CmdResult commit = RunGit(root, {"commit", "-m", msg}, {}, authorName);
        if (!commit.launched || commit.exitCode != 0) {
            error = DescribeGitError("git commit", commit);
            return false;
        }

        const CmdResult push = RunGit(root, {"push", "-u", "origin", "HEAD:" + branch}, token, authorName, kShortTimeoutMs);
        if (push.launched && push.exitCode == 0) {
            outPushed = true;
            return true;
        }
        error = DescribeGitError("git push", push);
    }
    return false;
}

// -----------------------------------------------------------------------------
// Background CloudSyncWorker
// -----------------------------------------------------------------------------

CloudSyncWorker::CloudSyncWorker() : m_thread(&CloudSyncWorker::Run, this) {}

CloudSyncWorker::~CloudSyncWorker() { Shutdown(); }

void CloudSyncWorker::Shutdown() {
    if (!m_thread.joinable()) return;
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void CloudSyncWorker::Enqueue(Task task, std::string status) {
    {
        std::lock_guard lock(m_mutex);
        m_pending = std::move(task);
        m_status = std::move(status);
    }
    m_wake.notify_all();
}

void CloudSyncWorker::EnqueueEnable(fs::path root, std::string repoUrl, std::string branch, std::string authorName, std::string token) {
    Task t;
    t.kind = CloudTaskKind::Enable;
    t.path = std::move(root);
    t.repoUrl = std::move(repoUrl);
    t.branch = std::move(branch);
    t.authorName = std::move(authorName);
    t.token = std::move(token);
    Enqueue(std::move(t), "Enabling Cloud Team Create...");
}

void CloudSyncWorker::EnqueueClone(std::string repoUrl, fs::path destParent, std::string branch, std::string token) {
    Task t;
    t.kind = CloudTaskKind::Clone;
    t.repoUrl = std::move(repoUrl);
    t.path = std::move(destParent);
    t.branch = std::move(branch);
    t.token = std::move(token);
    Enqueue(std::move(t), "Downloading Cloud Project...");
}

void CloudSyncWorker::EnqueuePull(fs::path root, std::string branch, std::string authorName, std::string token) {
    Task t;
    t.kind = CloudTaskKind::Pull;
    t.path = std::move(root);
    t.branch = std::move(branch);
    t.authorName = std::move(authorName);
    t.token = std::move(token);
    Enqueue(std::move(t), "Pulling latest Cloud changes...");
}

void CloudSyncWorker::EnqueuePush(fs::path root, std::string branch, std::string authorName, std::string commitMessage, std::string token) {
    Task t;
    t.kind = CloudTaskKind::Push;
    t.path = std::move(root);
    t.branch = std::move(branch);
    t.authorName = std::move(authorName);
    t.commitMessage = std::move(commitMessage);
    t.token = std::move(token);
    Enqueue(std::move(t), "Syncing changes to Cloud...");
}

bool CloudSyncWorker::IsBusy() const {
    std::lock_guard lock(m_mutex);
    return m_active || m_pending.has_value();
}

std::string CloudSyncWorker::StatusText() const {
    std::lock_guard lock(m_mutex);
    return m_status;
}

bool CloudSyncWorker::TakeFinished(CloudSyncResult& out) {
    std::lock_guard lock(m_mutex);
    if (!m_finished) return false;
    out = std::move(*m_finished);
    m_finished.reset();
    return true;
}

void CloudSyncWorker::Run() {
    for (;;) {
        Task task;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || m_pending.has_value(); });
            if (m_stop && !m_pending.has_value()) break;
            task = std::move(*m_pending);
            m_pending.reset();
            m_active = true;
        }

        CloudSyncResult res;
        res.kind = task.kind;
        switch (task.kind) {
            case CloudTaskKind::Enable:
                res.ok = GitCloudSync::EnableAndInitialPush(task.path, task.repoUrl, task.branch, task.authorName, task.token, res.error);
                break;
            case CloudTaskKind::Clone:
                res.ok = GitCloudSync::CloneOrOpen(task.repoUrl, task.path, task.branch, task.token, res.folder, res.error);
                break;
            case CloudTaskKind::Pull:
                res.ok = GitCloudSync::PullLatest(task.path, task.branch, task.authorName, task.token, res.updated, res.backupBranch, res.error);
                break;
            case CloudTaskKind::Push:
                res.ok = GitCloudSync::PushAuthoritative(task.path, task.branch, task.authorName, task.commitMessage, task.token, res.pushed, res.error);
                break;
            case CloudTaskKind::None:
                break;
        }

        {
            std::lock_guard lock(m_mutex);
            m_active = false;
            m_finished = std::move(res);
            if (!m_pending) m_status.clear();
        }
    }
}

} // namespace velvet
