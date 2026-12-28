#include "engine/scripting/TaskScheduler.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include <lualib.h>

#include "engine/core/Log.hpp"

namespace velvet {

namespace {

constexpr const char* kSchedulerRegKey = "__VELVET_TASK_SCHEDULER_PTR";
constexpr double      kTimeEpsilon     = 1e-9;

void SetTableFn(lua_State* L, int tableIdx, const char* name, lua_CFunction fn) {
    const int absIdx = (tableIdx < 0) ? (lua_gettop(L) + tableIdx + 1) : tableIdx;
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, absIdx, name);
}

} // namespace

TaskScheduler::~TaskScheduler() {
    Shutdown();
}

TaskScheduler* TaskScheduler::FromState(lua_State* L) {
    if (!L) return nullptr;
    lua_getfield(L, LUA_REGISTRYINDEX, kSchedulerRegKey);
    auto* sched = static_cast<TaskScheduler*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return sched;
}

void TaskScheduler::Init(lua_State* mainL) {
    Shutdown();
    m_mainL = mainL;
    m_now   = 0.0;
    m_frame = 0;
    m_seq   = 0;

    if (!m_mainL) return;

    lua_pushlightuserdata(m_mainL, this);
    lua_setfield(m_mainL, LUA_REGISTRYINDEX, kSchedulerRegKey);

    // Register global `task` library
    lua_newtable(m_mainL);
    SetTableFn(m_mainL, -1, "wait",   Lua_TaskWait);
    SetTableFn(m_mainL, -1, "spawn",  Lua_TaskSpawn);
    SetTableFn(m_mainL, -1, "defer",  Lua_TaskDefer);
    SetTableFn(m_mainL, -1, "delay",  Lua_TaskDelay);
    SetTableFn(m_mainL, -1, "cancel", Lua_TaskCancel);
    lua_setreadonly(m_mainL, -1, 1);
    lua_setglobal(m_mainL, "task");

    // Legacy Roblox global aliases (wait, spawn, delay -> task.*)
    lua_pushcfunction(m_mainL, Lua_TaskWait,  "wait");  lua_setglobal(m_mainL, "wait");
    lua_pushcfunction(m_mainL, Lua_TaskSpawn, "spawn"); lua_setglobal(m_mainL, "spawn");
    lua_pushcfunction(m_mainL, Lua_TaskDelay, "delay"); lua_setglobal(m_mainL, "delay");
}

void TaskScheduler::Shutdown() {
    if (!m_mainL) {
        while (!m_timers.empty()) m_timers.pop();
        m_deferred.clear();
        m_threads.clear();
        m_freePool.clear();
        m_cancelHook = nullptr;
        return;
    }

    // Release any pending timer argument refs
    while (!m_timers.empty()) {
        TimerEntry entry = std::move(const_cast<TimerEntry&>(m_timers.top()));
        m_timers.pop();
        ReleaseArgRefs(entry.argRefs);
    }

    // Release any pending deferred argument refs
    for (auto& entry : m_deferred) {
        ReleaseArgRefs(entry.argRefs);
    }
    m_deferred.clear();

    // Reset and unref every tracked coroutine
    auto threads = std::move(m_threads);
    m_threads.clear();
    for (auto& [co, rec] : threads) {
        if (co && co != m_mainL) {
            const int st = lua_costatus(m_mainL, co);
            if (st == LUA_COSUS || st == LUA_COFIN || st == LUA_COERR) {
                lua_resetthread(co);
            }
        }
        if (rec.threadRef != LUA_NOREF) {
            lua_unref(m_mainL, rec.threadRef);
        }
    }

    // Reset and unref pooled worker threads
    for (auto& pt : m_freePool) {
        if (pt.co && pt.co != m_mainL) {
            const int st = lua_costatus(m_mainL, pt.co);
            if (st == LUA_COSUS || st == LUA_COFIN || st == LUA_COERR) {
                lua_resetthread(pt.co);
            }
        }
        if (pt.ref != LUA_NOREF) {
            lua_unref(m_mainL, pt.ref);
        }
    }
    m_freePool.clear();

    lua_pushnil(m_mainL);
    lua_setfield(m_mainL, LUA_REGISTRYINDEX, kSchedulerRegKey);

    m_mainL      = nullptr;
    m_now        = 0.0;
    m_frame      = 0;
    m_seq        = 0;
    m_cancelHook = nullptr;
}

void TaskScheduler::ReleaseArgRefs(std::vector<int>& refs) {
    if (m_mainL) {
        for (int ref : refs) {
            if (ref != LUA_NOREF) lua_unref(m_mainL, ref);
        }
    }
    refs.clear();
}

TaskScheduler::ThreadRecord& TaskScheduler::EnsureTracked(
    lua_State* co, int threadStackIdx, lua_State* stackOwner, bool pooled
) {
    auto it = m_threads.find(co);
    if (it != m_threads.end()) {
        it->second.cancelled = false;
        return it->second;
    }

    ThreadRecord rec;
    rec.threadRef  = lua_ref(stackOwner, threadStackIdx);
    rec.generation = 1;
    rec.pooled     = pooled;
    auto [inserted, _] = m_threads.emplace(co, rec);
    return inserted->second;
}

TaskScheduler::ThreadRecord& TaskScheduler::EnsureTrackedSelf(lua_State* co) {
    auto it = m_threads.find(co);
    if (it != m_threads.end()) {
        it->second.cancelled = false;
        return it->second;
    }

    lua_pushthread(co);
    const int ref = lua_ref(co, -1);
    lua_pop(co, 1);

    ThreadRecord rec;
    rec.threadRef  = ref;
    rec.generation = 1;
    rec.pooled     = false;
    auto [inserted, _] = m_threads.emplace(co, rec);
    return inserted->second;
}

void TaskScheduler::ReleaseThread(lua_State* co, bool allowRecycle) {
    auto it = m_threads.find(co);
    if (it == m_threads.end()) return;

    const ThreadRecord rec = it->second;
    m_threads.erase(it);

    if (!m_mainL) return;

    if (allowRecycle && rec.pooled && !rec.cancelled && co != m_mainL && m_freePool.size() < kMaxPooledThreads) {
        const int st = lua_costatus(m_mainL, co);
        if (st == LUA_COFIN || st == LUA_COERR || st == LUA_COSUS) {
            lua_resetthread(co);
            m_freePool.push_back(PooledThread{co, rec.threadRef});
            return;
        }
    }

    if (rec.threadRef != LUA_NOREF) {
        lua_unref(m_mainL, rec.threadRef);
    }
}

void TaskScheduler::LogThreadError(lua_State* co, int status) const {
    if (!co) return;
    const char* err = lua_tostring(co, -1);
    std::string msg = err ? err : ("Luau coroutine error (status " + std::to_string(status) + ")");
    const char* trace = lua_debugtrace(co);
    if (trace && *trace) {
        msg += "\n";
        msg += trace;
    }
    Logger::Error(msg);
}

void TaskScheduler::ResumeTrackedThread(lua_State* co, lua_State* from, int nargs) {
    if (!m_mainL || !co) return;

    {
        auto it = m_threads.find(co);
        if (it != m_threads.end()) {
            it->second.inScheduler = false;
        }
    }

    const int status = lua_resume(co, from, nargs);
    if (!m_mainL) return; // Shutdown occurred during resume

    if (status == LUA_YIELD) {
        // Keep thread pinned ONLY if it yielded back into our scheduler (task.wait, Signal:Wait, WaitForChild).
        // If user code called raw coroutine.yield(), release our scheduler pin so we don't leak it.
        auto it = m_threads.find(co);
        if (it != m_threads.end() && !it->second.inScheduler) {
            ReleaseThread(co, false);
        }
        return;
    }

    if (status != LUA_OK) {
        LogThreadError(co, status);
    }

    // Thread completed or errored: recycle if pooled, else unref.
    ReleaseThread(co, true);
}

void TaskScheduler::SpawnPreparedThread(lua_State* ownerStack, lua_State* co, int nargs) {
    if (!m_mainL || !co || !ownerStack) return;
    EnsureTracked(co, -1, ownerStack, false);
    lua_pop(ownerStack, 1); // Pop thread from ownerStack now that it is pinned
    ResumeTrackedThread(co, nullptr, nargs);
}

void TaskScheduler::DispatchCallback(int fnRef, const std::function<int(lua_State*)>& pushArgs) {
    if (!m_mainL || fnRef == LUA_NOREF) return;

    lua_State* co = nullptr;
    int ref = LUA_NOREF;

    if (!m_freePool.empty()) {
        PooledThread pt = m_freePool.back();
        m_freePool.pop_back();
        co  = pt.co;
        ref = pt.ref;
        ThreadRecord rec;
        rec.threadRef  = ref;
        rec.generation = 1;
        rec.pooled     = true;
        m_threads[co]  = rec;
    } else {
        co = lua_newthread(m_mainL);
        EnsureTracked(co, -1, m_mainL, true);
        lua_pop(m_mainL, 1);
    }

    lua_getref(co, fnRef);
    const int nargs = pushArgs ? pushArgs(co) : 0;
    ResumeTrackedThread(co, nullptr, nargs);
}

TaskScheduler::WaitToken TaskScheduler::SuspendCurrentThread(lua_State* L) {
    if (!m_mainL || !L) return {};
    ThreadRecord& rec = EnsureTrackedSelf(L);
    ++rec.generation;
    rec.inScheduler = true;
    rec.cancelled   = false;
    return WaitToken{L, rec.generation};
}

void TaskScheduler::ScheduleWaitTimeout(const WaitToken& token, double timeoutSeconds) {
    if (!m_mainL || !token) return;
    const double dur = (std::isfinite(timeoutSeconds) && timeoutSeconds > 0.0) ? timeoutSeconds : 0.0;
    TimerEntry entry;
    entry.wakeTime   = m_now + dur;
    entry.startTime  = m_now;
    entry.minFrame   = m_frame + 1;
    entry.seq        = ++m_seq;
    entry.co         = token.co;
    entry.generation = token.generation;
    entry.kind       = TimerKind::WaitTimeout;
    entry.nargs      = 0;
    m_timers.push(std::move(entry));
}

bool TaskScheduler::IsWaiterActive(const WaitToken& token) const {
    if (!m_mainL || !token) return false;
    auto it = m_threads.find(token.co);
    if (it == m_threads.end()) return false;
    const ThreadRecord& rec = it->second;
    return !rec.cancelled && rec.inScheduler && rec.generation == token.generation;
}

bool TaskScheduler::ResumeWaiter(const WaitToken& token, const std::function<int(lua_State*)>& pushResults) {
    if (!IsWaiterActive(token)) return false;

    auto it = m_threads.find(token.co);
    ++it->second.generation; // Invalidate any pending timeout entry for this WaitToken
    it->second.inScheduler = false;

    const int nresults = pushResults ? pushResults(token.co) : 0;
    ResumeTrackedThread(token.co, nullptr, nresults);
    return true;
}

bool TaskScheduler::DeferWaiter(const WaitToken& token, const std::function<int(lua_State*)>& pushResults) {
    if (!IsWaiterActive(token)) return false;

    auto it = m_threads.find(token.co);
    ++it->second.generation; // Invalidates any pending WaitTimeout timer entry in the min-heap
    it->second.inScheduler = true;

    const int nresults = pushResults ? pushResults(token.co) : 0;
    DeferredEntry entry;
    entry.co         = token.co;
    entry.generation = it->second.generation;
    entry.nargs      = nresults;
    m_deferred.push_back(std::move(entry));
    return true;
}

bool TaskScheduler::CancelThread(lua_State* caller, lua_State* co) {
    if (!m_mainL || !co) return false;
    if (co == m_mainL || co == caller) return false;

    const int st = lua_costatus(caller ? caller : m_mainL, co);
    if (st == LUA_CORUN || st == LUA_CONOR) return false;

    auto it = m_threads.find(co);
    if (it != m_threads.end()) {
        ++it->second.generation;
        it->second.cancelled   = true;
        it->second.inScheduler = false;
    }

    if (m_cancelHook) {
        m_cancelHook(co);
    }

    if (st == LUA_COSUS || st == LUA_COFIN || st == LUA_COERR) {
        lua_resetthread(co);
    }

    ReleaseThread(co, false);
    return true;
}

void TaskScheduler::AdvanceAndRunTimers(double dt) {
    if (!m_mainL) return;
    if (!std::isfinite(dt) || dt < 0.0) dt = 0.0;

    ++m_frame;
    m_now += dt;

    // Pop all currently due timers BEFORE resuming any coroutine, so a newly scheduled task.wait(0)
    // cannot re-trigger inside the same frame.
    std::vector<TimerEntry> due;
    while (!m_timers.empty()) {
        const TimerEntry& top = m_timers.top();
        if (top.wakeTime > m_now + kTimeEpsilon) break;
        if (top.minFrame > m_frame) break;
        due.push_back(std::move(const_cast<TimerEntry&>(top)));
        m_timers.pop();
    }

    for (auto& entry : due) {
        if (!m_mainL) {
            ReleaseArgRefs(entry.argRefs);
            continue;
        }

        auto it = m_threads.find(entry.co);
        if (it == m_threads.end() || it->second.cancelled || !it->second.inScheduler ||
            it->second.generation != entry.generation) {
            ReleaseArgRefs(entry.argRefs);
            continue;
        }

        ++it->second.generation;
        it->second.inScheduler = false;

        int nargs = entry.nargs;
        if (entry.kind == TimerKind::TaskWait) {
            const double elapsed = m_now - entry.startTime;
            lua_pushnumber(entry.co, elapsed);
            nargs = 1;
        } else if (entry.kind == TimerKind::WaitTimeout) {
            lua_pushnil(entry.co);
            nargs = 1;
        } else if (!entry.argRefs.empty()) {
            luaL_checkstack(entry.co, static_cast<int>(entry.argRefs.size()) + 2, "too many arguments");
            for (int ref : entry.argRefs) {
                lua_getref(entry.co, ref);
                lua_unref(m_mainL, ref);
            }
            entry.argRefs.clear();
        }

        ResumeTrackedThread(entry.co, nullptr, nargs);
    }
}

void TaskScheduler::FlushDeferred() {
    if (!m_mainL) return;

    int passes = 0;
    while (!m_deferred.empty() && passes < kMaxDeferPasses && m_mainL != nullptr) {
        ++passes;
        std::vector<DeferredEntry> batch;
        batch.swap(m_deferred);

        for (auto& entry : batch) {
            if (!m_mainL) {
                ReleaseArgRefs(entry.argRefs);
                continue;
            }

            auto it = m_threads.find(entry.co);
            if (it == m_threads.end() || it->second.cancelled || !it->second.inScheduler ||
                it->second.generation != entry.generation) {
                ReleaseArgRefs(entry.argRefs);
                continue;
            }

            ++it->second.generation;
            it->second.inScheduler = false;

            if (!entry.argRefs.empty()) {
                luaL_checkstack(entry.co, static_cast<int>(entry.argRefs.size()) + 2, "too many arguments");
                for (int ref : entry.argRefs) {
                    lua_getref(entry.co, ref);
                    lua_unref(m_mainL, ref);
                }
                entry.argRefs.clear();
            }

            ResumeTrackedThread(entry.co, nullptr, entry.nargs);
        }
    }

    if (!m_deferred.empty()) {
        Logger::Warn("[TaskScheduler] Maximum task.defer re-entrancy depth reached; remaining tasks deferred to next frame.");
    }
}

// -----------------------------------------------------------------------------
// Luau `task` library C functions
// -----------------------------------------------------------------------------

bool TaskScheduler::PrepareFnOrThread(
    lua_State* L,
    int targetIdx,
    int firstArgIdx,
    lua_State*& outCo,
    int& outNargs,
    std::vector<int>& outArgRefs
) {
    const int top = lua_gettop(L);
    outNargs = std::max(0, top - firstArgIdx + 1);
    outArgRefs.clear();

    if (lua_isfunction(L, targetIdx)) {
        outCo = lua_newthread(L); // Left on top of L's stack as return value!
        luaL_checkstack(outCo, outNargs + 2, "too many arguments");
        lua_xpush(L, outCo, targetIdx);
        for (int i = firstArgIdx; i <= top; ++i) {
            lua_xpush(L, outCo, i);
        }
        return true;
    }

    if (lua_isthread(L, targetIdx)) {
        outCo = lua_tothread(L, targetIdx);
        const int st = lua_costatus(L, outCo);
        if (st != LUA_COSUS) {
            luaL_error(L, "cannot resume non-suspended coroutine");
        }
        lua_pushvalue(L, targetIdx); // Push thread on top of L's stack as return value!
        outArgRefs.reserve(static_cast<size_t>(outNargs));
        for (int i = firstArgIdx; i <= top; ++i) {
            outArgRefs.push_back(lua_ref(L, i));
        }
        return true;
    }

    luaL_typeerror(L, targetIdx, "function or thread");
    return false;
}

int TaskScheduler::Lua_TaskWait(lua_State* L) {
    TaskScheduler* sched = FromState(L);
    if (!sched) luaL_error(L, "TaskScheduler unavailable");
    if (!lua_isyieldable(L)) luaL_error(L, "attempt to yield across metamethod/C-call boundary");

    double dur = luaL_optnumber(L, 1, 0.0);
    if (!std::isfinite(dur) || dur < 0.0) dur = 0.0;

    ThreadRecord& rec = sched->EnsureTrackedSelf(L);
    ++rec.generation;
    rec.inScheduler = true;
    rec.cancelled   = false;

    TimerEntry entry;
    entry.wakeTime   = sched->m_now + dur;
    entry.startTime  = sched->m_now;
    entry.minFrame   = sched->m_frame + 1;
    entry.seq        = ++sched->m_seq;
    entry.co         = L;
    entry.generation = rec.generation;
    entry.kind       = TimerKind::TaskWait;
    entry.nargs      = 0;
    sched->m_timers.push(std::move(entry));

    return lua_yield(L, 0);
}

int TaskScheduler::Lua_TaskSpawn(lua_State* L) {
    TaskScheduler* sched = FromState(L);
    if (!sched) luaL_error(L, "TaskScheduler unavailable");

    lua_State* co = nullptr;
    int nargs = 0;
    std::vector<int> argRefs;
    sched->PrepareFnOrThread(L, 1, 2, co, nargs, argRefs);
    // `co` is now on top of L's stack

    sched->EnsureTracked(co, -1, L, false);

    if (!argRefs.empty()) {
        luaL_checkstack(co, static_cast<int>(argRefs.size()) + 2, "too many arguments");
        for (int ref : argRefs) {
            lua_getref(co, ref);
            lua_unref(sched->m_mainL, ref);
        }
        argRefs.clear();
    }

    sched->ResumeTrackedThread(co, L, nargs);
    return 1; // Return `co`
}

int TaskScheduler::Lua_TaskDefer(lua_State* L) {
    TaskScheduler* sched = FromState(L);
    if (!sched) luaL_error(L, "TaskScheduler unavailable");

    lua_State* co = nullptr;
    int nargs = 0;
    std::vector<int> argRefs;
    sched->PrepareFnOrThread(L, 1, 2, co, nargs, argRefs);
    // `co` is now on top of L's stack

    ThreadRecord& rec = sched->EnsureTracked(co, -1, L, false);
    ++rec.generation;
    rec.inScheduler = true;
    rec.cancelled   = false;

    DeferredEntry entry;
    entry.co         = co;
    entry.generation = rec.generation;
    entry.nargs      = nargs;
    entry.argRefs    = std::move(argRefs);
    sched->m_deferred.push_back(std::move(entry));

    return 1; // Return `co`
}

int TaskScheduler::Lua_TaskDelay(lua_State* L) {
    TaskScheduler* sched = FromState(L);
    if (!sched) luaL_error(L, "TaskScheduler unavailable");

    double dur = luaL_checknumber(L, 1);
    if (!std::isfinite(dur) || dur < 0.0) dur = 0.0;

    lua_State* co = nullptr;
    int nargs = 0;
    std::vector<int> argRefs;
    sched->PrepareFnOrThread(L, 2, 3, co, nargs, argRefs);
    // `co` is now on top of L's stack

    ThreadRecord& rec = sched->EnsureTracked(co, -1, L, false);
    ++rec.generation;
    rec.inScheduler = true;
    rec.cancelled   = false;

    TimerEntry entry;
    entry.wakeTime   = sched->m_now + dur;
    entry.startTime  = sched->m_now;
    entry.minFrame   = sched->m_frame + 1;
    entry.seq        = ++sched->m_seq;
    entry.co         = co;
    entry.generation = rec.generation;
    entry.kind       = TimerKind::TaskDelay;
    entry.nargs      = nargs;
    entry.argRefs    = std::move(argRefs);
    sched->m_timers.push(std::move(entry));

    return 1; // Return `co`
}

int TaskScheduler::Lua_TaskCancel(lua_State* L) {
    TaskScheduler* sched = FromState(L);
    if (!sched) luaL_error(L, "TaskScheduler unavailable");

    lua_State* co = lua_tothread(L, 1);
    luaL_argexpected(L, co != nullptr, 1, "thread");

    if (!sched->CancelThread(L, co)) {
        luaL_error(L, "cannot cancel thread");
    }
    return 0;
}

} // namespace velvet
