#pragma once

#include <cstdint>
#include <functional>
#include <queue>
#include <unordered_map>
#include <vector>

#include <lua.h>

namespace velvet {

// Fast C++20 coroutine scheduler for Luau (Roblox-compatible `task` library + Signal:Wait + WaitForChild).
// Uses an O(log N) min-heap timer queue, an end-of-frame deferred queue, and a recycled worker thread pool
// (via lua_resetthread) so per-frame Heartbeat callbacks incur zero Luau heap allocations / GC stutter.
class TaskScheduler {
public:
    struct WaitToken {
        lua_State* co         = nullptr;
        uint64_t   generation = 0;

        explicit operator bool() const { return co != nullptr; }
    };

    TaskScheduler() = default;
    ~TaskScheduler();

    TaskScheduler(const TaskScheduler&) = delete;
    TaskScheduler& operator=(const TaskScheduler&) = delete;

    // Initializes the scheduler on the main Luau state and registers `task.*` plus legacy `wait`/`spawn`/`delay`.
    void Init(lua_State* mainL);

    // Cancels and releases all pending coroutines, timers, deferred tasks, and pooled threads.
    // Must be called before lua_close(mainL).
    void Shutdown();

    // Optional hook invoked whenever task.cancel(co) cancels a coroutine, so external waiter queues
    // (Signal:Wait, WaitForChild) can prune immediately.
    void SetCancelHook(std::function<void(lua_State*)> hook) { m_cancelHook = std::move(hook); }

    // Advances scheduler clock by `dt` and resumes all expired timer entries (task.wait / task.delay / timeouts).
    void AdvanceAndRunTimers(double dt);

    // Drains the deferred queue (`task.defer`) at the end of the current frame or resumption cycle.
    void FlushDeferred();

    // Spawns and immediately resumes a freshly prepared coroutine (e.g., Script startup or CommandBar snippet).
    // Expects the target function + `nargs` arguments already pushed on `co`, and `co` itself on top of `ownerStack`
    // (which will be popped by this call).
    void SpawnPreparedThread(lua_State* ownerStack, lua_State* co, int nargs);

    // Dispatches a signal callback (`fnRef`) in a pooled yieldable coroutine (zero alloc if it does not yield).
    // `pushArgs(co)` pushes arguments onto `co` and returns argument count.
    void DispatchCallback(int fnRef, const std::function<int(lua_State*)>& pushArgs);

    // Pins the currently running yieldable coroutine `L` so external systems (Signal:Wait, WaitForChild)
    // can suspend it via `return lua_yield(L, 0)` and later resume it with ResumeWaiter().
    WaitToken SuspendCurrentThread(lua_State* L);

    // Schedules a min-heap timeout for an already-suspended WaitToken (used by WaitForChild(name, timeout)).
    // If the waiter has not been resumed or cancelled before `timeoutSeconds`, it resumes with `nil`.
    void ScheduleWaitTimeout(const WaitToken& token, double timeoutSeconds);

    // Returns true if the WaitToken is still suspended and awaiting resumption (not resumed or cancelled).
    bool IsWaiterActive(const WaitToken& token) const;

    // Resumes a suspended WaitToken immediately if it is still active. Returns true if resumed.
    bool ResumeWaiter(const WaitToken& token, const std::function<int(lua_State*)>& pushResults);

    // Defers resumption of a suspended WaitToken to the end of the current frame (used by WaitForChild
    // so the creator finishes configuring properties on the new child before the waiter wakes).
    bool DeferWaiter(const WaitToken& token, const std::function<int(lua_State*)>& pushResults);

    // Cancels a Luau coroutine (invalidating any pending timers, deferred entries, or signal waiters).
    // Returns false if the thread cannot be cancelled (e.g., running/main thread).
    bool CancelThread(lua_State* caller, lua_State* co);

    // Diagnostics / clock accessors
    double Clock() const { return m_now; }
    uint64_t FrameCount() const { return m_frame; }
    size_t ActiveThreadCount() const { return m_threads.size(); }
    size_t PendingTimerCount() const { return m_timers.size(); }
    size_t PendingDeferredCount() const { return m_deferred.size(); }

    static TaskScheduler* FromState(lua_State* L);

private:
    enum class TimerKind : uint8_t {
        TaskWait,
        TaskDelay,
        WaitTimeout
    };

    struct TimerEntry {
        double           wakeTime   = 0.0;
        double           startTime  = 0.0;
        uint64_t         minFrame   = 0;
        uint64_t         seq        = 0;
        lua_State*       co         = nullptr;
        uint64_t         generation = 0;
        TimerKind        kind       = TimerKind::TaskWait;
        int              nargs      = 0;
        std::vector<int> argRefs; // Used only when resuming a pre-existing thread with extra arguments
    };

    struct TimerCompare {
        bool operator()(const TimerEntry& a, const TimerEntry& b) const {
            if (a.wakeTime != b.wakeTime) return a.wakeTime > b.wakeTime;
            if (a.minFrame != b.minFrame) return a.minFrame > b.minFrame;
            return a.seq > b.seq;
        }
    };

    struct DeferredEntry {
        lua_State*       co         = nullptr;
        uint64_t         generation = 0;
        int              nargs      = 0;
        std::vector<int> argRefs;
    };

    struct ThreadRecord {
        int      threadRef   = LUA_NOREF;
        uint64_t generation  = 0;
        bool     inScheduler = false;
        bool     pooled      = false;
        bool     cancelled   = false;
    };

    struct PooledThread {
        lua_State* co  = nullptr;
        int        ref = LUA_NOREF;
    };

    // Pin/track helpers
    ThreadRecord& EnsureTracked(lua_State* co, int threadStackIdx, lua_State* stackOwner, bool pooled = false);
    ThreadRecord& EnsureTrackedSelf(lua_State* co);
    void ReleaseThread(lua_State* co, bool allowRecycle = true);
    void ReleaseArgRefs(std::vector<int>& refs);
    void ResumeTrackedThread(lua_State* co, lua_State* from, int nargs);
    void LogThreadError(lua_State* co, int status) const;

    // Luau C API bindings
    static int Lua_TaskWait(lua_State* L);
    static int Lua_TaskSpawn(lua_State* L);
    static int Lua_TaskDefer(lua_State* L);
    static int Lua_TaskDelay(lua_State* L);
    static int Lua_TaskCancel(lua_State* L);

    bool PrepareFnOrThread(
        lua_State* L,
        int targetIdx,
        int firstArgIdx,
        lua_State*& outCo,
        int& outNargs,
        std::vector<int>& outArgRefs
    );

    static constexpr size_t kMaxPooledThreads = 32;
    static constexpr int    kMaxDeferPasses   = 80;

    lua_State* m_mainL = nullptr;
    double     m_now   = 0.0;
    uint64_t   m_frame = 0;
    uint64_t   m_seq   = 0;

    std::unordered_map<lua_State*, ThreadRecord> m_threads;
    std::vector<PooledThread> m_freePool;
    std::priority_queue<TimerEntry, std::vector<TimerEntry>, TimerCompare> m_timers;
    std::vector<DeferredEntry> m_deferred;
    std::function<void(lua_State*)> m_cancelHook;
};

} // namespace velvet
