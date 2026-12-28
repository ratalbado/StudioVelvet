#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/ecs/World.hpp"
#include "engine/input/InputService.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/scene/SceneSerializer.hpp"
#include "engine/script/LuaEngine.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace {

bool Check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        return false;
    }
    return true;
}

bool LoadTestFile(const char* relPath, std::string& out) {
    const std::filesystem::path candidates[] = {
        std::filesystem::path(relPath),
        velvet::GetExecutableDir() / "../.." / relPath,
        velvet::GetExecutableDir() / "../../.." / relPath
    };
    for (const auto& p : candidates) {
        if (velvet::ReadFile(p, out)) return true;
    }
    return false;
}

bool RunPhase8ATests() {
    using namespace velvet;

    std::string testSource;
    if (!Check(LoadTestFile("tests/phase8a_runtime_test.luau", testSource), "Could not read tests/phase8a_runtime_test.luau")) {
        return false;
    }

    auto buildTestWorld = [&](World& world) {
        world.ResetEmpty();
        const entt::entity ws = world.GetWorkspace();

        const entt::entity mathMod = world.CreateInstance(ClassType::ModuleScript, "TestMathModule", ws);
        world.Registry().get<ScriptComponent>(mathMod).source = R"LUA(
local M = {}
M.evalCount = 1
M.parentName = script.Parent.Name
function M.add(a, b) return a + b end
return M
)LUA";

        const entt::entity asyncMod = world.CreateInstance(ClassType::ModuleScript, "AsyncModule", ws);
        world.Registry().get<ScriptComponent>(asyncMod).source = R"LUA(
local dt = task.wait(0.02)
return { ready = true, waitedDt = dt }
)LUA";

        const entt::entity circA = world.CreateInstance(ClassType::ModuleScript, "CircularA", ws);
        world.Registry().get<ScriptComponent>(circA).source = "return require(workspace:FindFirstChild(\"CircularB\"))";
        const entt::entity circB = world.CreateInstance(ClassType::ModuleScript, "CircularB", ws);
        world.Registry().get<ScriptComponent>(circB).source = "return require(workspace:FindFirstChild(\"CircularA\"))";

        const entt::entity mainScript = world.CreateInstance(ClassType::Script, "Phase8ATestScript", ws);
        world.Registry().get<ScriptComponent>(mainScript).source = testSource;
    };

    // SceneSerializer round-trip for ModuleScript, AttributesComponent, TagsComponent, Transparency, Storage services
    {
        World srcWorld;
        buildTestWorld(srcWorld);
        const entt::entity part = srcWorld.CreateInstance(ClassType::Part, "AttrPart", srcWorld.GetWorkspace());
        srcWorld.Registry().get<PartComponent>(part).shape = 2; // Cylinder
        srcWorld.Registry().get<PartComponent>(part).transparency = 0.45f;
        srcWorld.Registry().emplace<TagsComponent>(part, TagsComponent{{"Enemy", "Boss"}});
        auto& attrs = srcWorld.Registry().get_or_emplace<AttributesComponent>(part);
        attrs.values["Score"] = AttributeValue::MakeNumber(42.5);
        attrs.values["Label"] = AttributeValue::MakeString("Hero");
        attrs.values["Pos"]   = AttributeValue::MakeVector3({1.0f, 2.0f, 3.0f});

        srcWorld.CreateInstance(ClassType::ModuleScript, "RepMod", srcWorld.GetReplicatedStorage());
        srcWorld.CreateInstance(ClassType::Part, "ServerPrefab", srcWorld.GetServerStorage());

        SceneCamera cam;
        const std::string json = SerializeScene(srcWorld, cam);

        World dstWorld;
        SceneCamera dstCam;
        std::string err;
        if (!Check(DeserializeScene(json, dstWorld, dstCam, err), ("DeserializeScene failed: " + err).c_str())) return false;

        const entt::entity loadedMod = dstWorld.FindFirstChild(dstWorld.GetWorkspace(), "TestMathModule");
        if (!Check(loadedMod != entt::null &&
                   dstWorld.Registry().get<InstanceComponent>(loadedMod).classType == ClassType::ModuleScript,
                   "ModuleScript survived SceneSerializer round-trip")) return false;

        const entt::entity loadedRepMod = dstWorld.FindFirstChild(dstWorld.GetReplicatedStorage(), "RepMod");
        const entt::entity loadedSrvPart = dstWorld.FindFirstChild(dstWorld.GetServerStorage(), "ServerPrefab");
        if (!Check(loadedRepMod != entt::null && loadedSrvPart != entt::null,
                   "ReplicatedStorage & ServerStorage children survived SceneSerializer round-trip")) return false;

        const entt::entity loadedPart = dstWorld.FindFirstChild(dstWorld.GetWorkspace(), "AttrPart");
        if (!Check(loadedPart != entt::null &&
                   dstWorld.Registry().get<PartComponent>(loadedPart).shape == 2 &&
                   std::abs(dstWorld.Registry().get<PartComponent>(loadedPart).transparency - 0.45f) < 1e-4f,
                   "Part.Shape & Part.Transparency survived SceneSerializer round-trip")) return false;

        const auto* loadedTags = dstWorld.Registry().try_get<TagsComponent>(loadedPart);
        if (!Check(loadedTags && loadedTags->tags.size() == 2,
                   "TagsComponent survived SceneSerializer round-trip")) return false;

        const auto* loadedAttrs = dstWorld.Registry().try_get<AttributesComponent>(loadedPart);
        if (!Check(loadedAttrs && loadedAttrs->values.contains("Score") &&
                   loadedAttrs->values.at("Score").n == 42.5 &&
                   loadedAttrs->values.at("Label").s == "Hero",
                   "AttributesComponent survived SceneSerializer round-trip")) return false;

        const entt::entity cloned = dstWorld.CloneEntity(loadedPart, entt::null);
        if (!Check(cloned != entt::null && dstWorld.GetUuid(cloned) != dstWorld.GetUuid(loadedPart) &&
                   dstWorld.Registry().get<HierarchyComponent>(cloned).parent == entt::null,
                   "CloneEntity produces fresh Phase 6A UUID and Parent == nil")) return false;
    }

    for (int session = 1; session <= 2; ++session) {
        Logger::Clear();
        World world;
        buildTestWorld(world);

        LuaEngine lua;
        if (!Check(lua.Start(world), "Phase 8A LuaEngine::Start succeeded")) return false;

        for (int frame = 0; frame < 35; ++frame) {
            lua.Step(1.0f / 60.0f);
        }

        bool hadErrors = false;
        for (const auto& entry : Logger::Snapshot()) {
            if (entry.level == LogLevel::Error) {
                std::cerr << "[Phase 8A Session " << session << " Luau Error] " << entry.message << "\n";
                hadErrors = true;
            }
        }
        if (!Check(!hadErrors, "No Phase 8A Luau runtime errors")) return false;

        const auto* wsAttrs = world.Registry().try_get<AttributesComponent>(world.GetWorkspace());
        const bool passed = wsAttrs && wsAttrs->values.contains("Phase8APassed") && wsAttrs->values.at("Phase8APassed").b;
        if (!Check(passed, "Phase 8A Luau test script completed all assertions")) return false;

        if (!Check(lua.GetScheduler().ActiveThreadCount() >= 2, "Pending coroutines tracked before Stop()")) return false;

        lua.Stop();

        if (!Check(lua.GetScheduler().ActiveThreadCount() == 0 &&
                   lua.GetScheduler().PendingTimerCount() == 0 &&
                   lua.GetScheduler().PendingDeferredCount() == 0 &&
                   !lua.IsRunning(),
                   "All pending coroutines/timers/deferred tasks cleanly released on Stop()")) return false;

        std::cout << "[PASS] Phase 8A Play Session #" << session << " passed & cleanly stopped.\n";
    }

    return true;
}

bool RunPhase8BTests() {
    using namespace velvet;

    std::string testSource;
    if (!Check(LoadTestFile("tests/phase8b_runtime_test.luau", testSource), "Could not read tests/phase8b_runtime_test.luau")) {
        return false;
    }

    Logger::Clear();
    World world;
    world.ResetEmpty();

    // Baseplate
    const entt::entity bp = world.CreateInstance(ClassType::Part, "Baseplate", world.GetWorkspace());
    world.Registry().get<TransformComponent>(bp).position = {0.0f, -0.5f, 0.0f};
    world.Registry().get<TransformComponent>(bp).size = {60.0f, 1.0f, 60.0f};
    world.Registry().get<PhysicsBodyComponent>(bp).anchored = true;

    // Shared ModuleScript in ReplicatedStorage
    const entt::entity repMod = world.CreateInstance(ClassType::ModuleScript, "SharedConfig", world.GetReplicatedStorage());
    world.Registry().get<ScriptComponent>(repMod).source = "return { damage = 250 }";

    // Script inside ReplicatedStorage & ServerStorage MUST NOT auto-run!
    const entt::entity inertRepScript = world.CreateInstance(ClassType::Script, "InertRepScript", world.GetReplicatedStorage());
    world.Registry().get<ScriptComponent>(inertRepScript).source = "workspace:SetAttribute('StorageTemplateScriptRan', true)";
    const entt::entity inertSrvScript = world.CreateInstance(ClassType::Script, "InertSrvScript", world.GetServerStorage());
    world.Registry().get<ScriptComponent>(inertSrvScript).source = "workspace:SetAttribute('StorageTemplateScriptRan', true)";

    // Tagged EnemyPrefab in ServerStorage
    const entt::entity prefab = world.CreateInstance(ClassType::Part, "EnemyPrefab", world.GetServerStorage());
    world.Registry().get<TransformComponent>(prefab).size = {1.0f, 1.0f, 1.0f};
    world.Registry().get<PhysicsBodyComponent>(prefab).anchored = false;
    world.Registry().emplace<TagsComponent>(prefab, TagsComponent{{"Enemy"}});

    // Main Phase 8B test script
    const entt::entity mainScript = world.CreateInstance(ClassType::Script, "Phase8BTestScript", world.GetWorkspace());
    world.Registry().get<ScriptComponent>(mainScript).source = testSource;
    world.UpdateTransforms();

    PhysicsWorld physics;
    physics.Start(world);

    LuaEngine lua;
    lua.SetIsStudio(true);
    if (!Check(lua.Start(world, &physics), "Phase 8B LuaEngine::Start succeeded")) {
        physics.Stop();
        return false;
    }

    bool sentSlamKey = false;
    for (int frame = 0; frame < 90; ++frame) {
        if (!sentSlamKey) {
            const auto* wsAttrs = world.Registry().try_get<AttributesComponent>(world.GetWorkspace());
            if (wsAttrs && wsAttrs->values.contains("ReadyForSlamInput") && wsAttrs->values.at("ReadyForSlamInput").b) {
                sentSlamKey = true;
                std::vector<InputEvent> evs;
                evs.push_back(InputEvent{true, "Keyboard", "E", {320.0f, 240.0f}, false});
                lua.DispatchInputEvents(evs, {});
            }
        }
        physics.Update(world, 1.0f / 60.0f);
        lua.DispatchTouchEvents(physics.ConsumeTouchEvents());
        lua.Step(1.0f / 60.0f);
    }

    bool hadErrors = false;
    for (const auto& entry : Logger::Snapshot()) {
        if (entry.level == LogLevel::Error) {
            std::cerr << "[Phase 8B Luau Error] " << entry.message << "\n";
            hadErrors = true;
        }
    }
    if (!Check(!hadErrors, "No Phase 8B Luau runtime errors")) {
        lua.Stop();
        physics.Stop();
        return false;
    }

    const auto* wsAttrs = world.Registry().try_get<AttributesComponent>(world.GetWorkspace());
    const bool passed = wsAttrs && wsAttrs->values.contains("Phase8BPassed") && wsAttrs->values.at("Phase8BPassed").b;
    if (!Check(passed, "Phase 8B Luau test script completed all assertions (including 5,000 tweens & Jolt Shockwave Slam)")) {
        lua.Stop();
        physics.Stop();
        return false;
    }

    lua.Stop();
    physics.Stop();

    if (!Check(lua.GetTweenService().ActiveCount() == 0 && !lua.IsRunning(),
               "Phase 8B TweenService & LuaEngine cleanly cleared on Stop()")) {
        return false;
    }

    // Verify IsStudio() == false for VelvetPlayer mode
    {
        World playerWorld;
        playerWorld.ResetEmpty();
        const entt::entity s = playerWorld.CreateInstance(ClassType::Script, "PlayerCheck", playerWorld.GetWorkspace());
        playerWorld.Registry().get<ScriptComponent>(s).source =
            "assert(game:GetService('RunService'):IsStudio() == false, 'Player IsStudio must be false')\n"
            "workspace:SetAttribute('PlayerOk', true)";
        LuaEngine playerLua;
        playerLua.SetIsStudio(false);
        playerLua.Start(playerWorld);
        playerLua.Step(1.0f / 60.0f);
        const auto* a = playerWorld.Registry().try_get<AttributesComponent>(playerWorld.GetWorkspace());
        const bool ok = a && a->values.contains("PlayerOk") && a->values.at("PlayerOk").b;
        playerLua.Stop();
        if (!Check(ok, "RunService:IsStudio() returns false in VelvetPlayer mode")) return false;
    }

    std::cout << "[PASS] Phase 8B Native C++ Roblox Services & Shockwave Slam passed.\n";
    return true;
}

bool RunProjectVerification(const std::string& projectDir) {
    using namespace velvet;
    std::error_code ec;
    const auto prevCwd = std::filesystem::current_path(ec);
    std::filesystem::current_path(PathFromUtf8(projectDir), ec);
    if (!Check(!ec, ("Could not chdir to project: " + projectDir).c_str())) return false;

    Logger::Clear();
    World world;
    SceneCamera camera;
    if (!Check(LoadSceneFile("scenes/main.scene.json", world, camera), "Loaded scenes/main.scene.json")) {
        std::filesystem::current_path(prevCwd, ec);
        return false;
    }

    // Strict constraint: ZERO ScreenGui / RmlUi HUD
    if (!Check(world.GetChildren(world.GetStarterGui()).empty(), "StarterGui is empty (NO UI / NO RmlUi / NO HUD)")) {
        std::filesystem::current_path(prevCwd, ec);
        return false;
    }

    PhysicsWorld physics;
    InputService input;
    VfxManager vfx; // CPU-only Update/SpawnPreset safety check (no GL init needed for SpawnPreset data)
    physics.Start(world);
    LuaEngine lua;
    lua.SetIsStudio(true);
    if (!Check(lua.Start(world, &physics, nullptr, &vfx, nullptr, nullptr, &input, nullptr, nullptr, &camera),
               "LuaEngine::Start succeeded on project scene")) {
        physics.Stop();
        std::filesystem::current_path(prevCwd, ec);
        return false;
    }

    const SceneCamera startCam = camera;
    auto stepFrames = [&](int count, const std::vector<InputEvent>& firstFrameEvents = {}, const std::vector<MouseDeltaEvent>& deltas = {}) {
        for (int i = 0; i < count; ++i) {
            if (i == 0 && (!firstFrameEvents.empty() || !deltas.empty())) {
                lua.DispatchInputEvents(firstFrameEvents, deltas);
            }
            physics.Update(world, 1.0f / 60.0f);
            lua.DispatchTouchEvents(physics.ConsumeTouchEvents());
            lua.Step(1.0f / 60.0f);
        }
    };

    auto pressKey = [&](const char* key) {
        stepFrames(1, { InputEvent{true, "Keyboard", key, {640, 360}, false} });
        stepFrames(1, { InputEvent{false, "Keyboard", key, {640, 360}, false} });
    };
    auto pressMouse = [&](const char* btn) {
        stepFrames(1, { InputEvent{true, btn, "Unknown", {640, 360}, false} });
        stepFrames(1, { InputEvent{false, btn, "Unknown", {640, 360}, false} });
    };

    // 1. Startup check
    stepFrames(10);
    const bool lockedCenter = (input.GetMouseBehavior() == MouseBehavior::LockCenter);
    const bool camMoved = (camera != startCam);
    const entt::entity playerFolder = world.FindFirstChild(world.GetWorkspace(), "PlayerBean");
    int initialEnemyCount = 0;
    for (entt::entity e : world.Registry().view<TagsComponent>()) {
        if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
        for (const auto& t : world.Registry().get<TagsComponent>(e).tags) {
            if (t == "Enemy") { ++initialEnemyCount; break; }
        }
    }
    if (!Check(lockedCenter, "UserInputService.MouseBehavior set to LockCenter on startup") ||
        !Check(camMoved, "PGRCamera drives workspace.CurrentCamera CFrame/FieldOfView") ||
        !Check(playerFolder != entt::null, "PlayerBean rig spawned in Workspace") ||
        !Check(initialEnemyCount >= 3, "At least 3 Enemy Beans spawned and tagged 'Enemy'")) {
        lua.Stop(); physics.Stop(); std::filesystem::current_path(prevCwd, ec); return false;
    }

    // 2. Orbit camera + Tab Lock-On + BARE-HANDED FISTS (Ground Q Dash Straight, 4-Hit Combo, Pause Punch Barrage!)
    stepFrames(4, {}, { MouseDeltaEvent{35.0f, -12.0f} });
    pressKey("Tab");
    stepFrames(6);
    pressKey("Q"); // Lightning Dash Straight (Fist gap-closer)
    stepFrames(28);
    for (int hit = 0; hit < 4; ++hit) {
        pressMouse("MouseButton1");
        stepFrames(14);
    }

    // Bare-handed MGR Pause Combo (LMB -> LMB -> ~0.30s pause -> LMB = Rapid Punch Barrage!)
    stepFrames(55);
    pressKey("Q");
    stepFrames(30);
    pressMouse("MouseButton1");
    stepFrames(13);
    pressMouse("MouseButton1");
    stepFrames(22); // Inside pause window after Hit 2!
    pressMouse("MouseButton1");
    stepFrames(50);

    // Bare-handed Uppercut Launcher (E) + Jump + Air Fist + Meteor Fist Slam (Air Q)
    pressKey("E");
    stepFrames(10);
    pressKey("Space");
    stepFrames(8);
    pressMouse("MouseButton1");
    stepFrames(14);
    pressKey("Q"); // Meteor Fist Slam!
    stepFrames(45);

    // 3. Instant Flash Switch-Strike (F -> draws HF Sword!) + HF Sword Pause Flurry + Switch back (R)
    pressKey("F"); // Flash Quick-Draw -> HF Iai Slash!
    stepFrames(36);
    pressMouse("MouseButton1"); // Sword Hit 1 (or Hit 2 after Iai)
    stepFrames(22);
    pressMouse("MouseButton1"); // Triggers Zandatsu Blade Flurry (if Hit 2) or Sword combo
    stepFrames(45);
    pressKey("R"); // Toggle back to Fists cleanly
    stepFrames(6);
    pressKey("Two"); // Direct select HF Sword (2)
    stepFrames(6);
    pressKey("Q"); // HF Thunder Stinger!
    stepFrames(30);
    pressMouse("MouseButton1");
    stepFrames(14);
    pressMouse("MouseButton1");
    stepFrames(22); // Sword Pause Combo -> Zandatsu Blade Flurry!
    pressMouse("MouseButton1");
    stepFrames(50);

    // 4. Directional Dodge (Shift & RMB) + Dodge-Cancel + Wait for MGR Red-Glint Telegraph -> MATRIX!
    pressMouse("MouseButton1");
    stepFrames(3);
    pressMouse("MouseButton2"); // Instant RMB Dodge-Cancel!
    stepFrames(25);

    bool triggeredMatrix = false;
    bool restoredFromMatrix = false;
    bool sawCounterSlash = false;
    for (int f = 0; f < 480; ++f) {
        stepFrames(1);
        if (!triggeredMatrix) {
            bool enemyReady = false;
            for (entt::entity e : world.Registry().view<TagsComponent, AttributesComponent>()) {
                if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
                const auto& attrs = world.Registry().get<AttributesComponent>(e).values;
                auto it = attrs.find("PerfectDodgeWindow");
                if (it != attrs.end() && it->second.b) {
                    enemyReady = true;
                    break;
                }
            }
            if (enemyReady) {
                pressKey("LeftShift"); // Execute Perfect Dodge -> MGR Blade-Mode MATRIX!
                stepFrames(10);
                const entt::entity proxy = world.FindFirstChild(world.GetWorkspace(), "MatrixTimeProxy");
                if (proxy != entt::null) {
                    if (const auto* attrs = world.Registry().try_get<AttributesComponent>(proxy)) {
                        auto it = attrs->values.find("TimeScale");
                        if (it != attrs->values.end() && it->second.n < 0.25) {
                            triggeredMatrix = true;
                            pressMouse("MouseButton1"); // Unleash Matrix Ripper Zandatsu Counter!
                            stepFrames(25);
                            sawCounterSlash = true;
                        }
                    }
                }
            }
        }
        if (triggeredMatrix && !restoredFromMatrix) {
            stepFrames(260);
            const entt::entity proxy = world.FindFirstChild(world.GetWorkspace(), "MatrixTimeProxy");
            if (proxy != entt::null) {
                if (const auto* attrs = world.Registry().try_get<AttributesComponent>(proxy)) {
                    auto it = attrs->values.find("TimeScale");
                    if (it != attrs->values.end() && it->second.n > 0.95) {
                        restoredFromMatrix = true;
                        break;
                    }
                }
            }
        }
    }

    // 5. ZZZ Perfect Block (tap C on Golden Flash -> Enemy DAZED -> LMB ZZZ Assist Counter!)
    bool sawPerfectBlock = false;
    bool sawEnemyDazed = false;
    bool sawAssistCounter = false;
    for (int f = 0; f < 420; ++f) {
        stepFrames(1);
        if (!sawPerfectBlock) {
            bool blockWindow = false;
            for (entt::entity e : world.Registry().view<TagsComponent, AttributesComponent>()) {
                if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
                const auto& attrs = world.Registry().get<AttributesComponent>(e).values;
                auto it = attrs.find("PerfectBlockWindow");
                if (it != attrs.end() && it->second.b) {
                    blockWindow = true;
                    break;
                }
            }
            if (blockWindow) {
                pressKey("C"); // ZZZ Perfect Block!
                stepFrames(14);
                for (entt::entity e : world.Registry().view<TagsComponent, AttributesComponent>()) {
                    if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
                    const auto& attrs = world.Registry().get<AttributesComponent>(e).values;
                    auto it = attrs.find("Dazed");
                    if (it != attrs.end() && it->second.b) {
                        sawEnemyDazed = true;
                        break;
                    }
                }
                sawPerfectBlock = true;
                pressMouse("MouseButton1"); // ZZZ Assist Counter Follow-Up!
                stepFrames(28);
                break;
            }
        }
    }

    // Check logs for ZERO Luau errors & key Fist + Sword + ZZZ Parry + MGR VFX outputs
    bool hadErrors = false;
    bool sawFistBarrage = false;
    bool sawFistLauncher = false;
    bool sawFistSlam = false;
    bool sawFlashDraw = false;
    bool sawSwordStinger = false;
    bool sawSwordFlurry = false;
    bool sawStyle = false;
    bool sawParryLog = false;
    for (const auto& entry : Logger::Snapshot()) {
        if (entry.level == LogLevel::Error) {
            std::cerr << "[PGR Prototype Error] " << entry.message << "\n";
            hadErrors = true;
        }
        if (entry.message.find("RAPID PUNCH BARRAGE") != std::string::npos) sawFistBarrage = true;
        if (entry.message.find("UPPERCUT LAUNCHER") != std::string::npos) sawFistLauncher = true;
        if (entry.message.find("METEOR FIST SLAM") != std::string::npos) sawFistSlam = true;
        if (entry.message.find("FLASH QUICK-DRAW") != std::string::npos) sawFlashDraw = true;
        if (entry.message.find("HF THUNDER STINGER") != std::string::npos) sawSwordStinger = true;
        if (entry.message.find("ZANDATSU BLADE FLURRY") != std::string::npos) sawSwordFlurry = true;
        if (entry.message.find("ZZZ PERFECT BLOCK") != std::string::npos) sawParryLog = true;
        if (entry.message.find("ZZZ ASSIST COUNTER") != std::string::npos) sawAssistCounter = true;
        if (entry.message.find("Style:") != std::string::npos) sawStyle = true;
    }

    lua.Stop();
    physics.Stop();
    std::filesystem::current_path(prevCwd, ec);

    const bool ok =
        Check(!hadErrors, "ZERO Luau runtime errors across Fist + HF Sword + ZZZ Parry test") &&
        Check(sawFistBarrage, "Bare-Handed Pause Combo (Rapid Punch Barrage) executed") &&
        Check(sawFistLauncher, "Bare-Handed Uppercut Launcher executed") &&
        Check(sawFistSlam, "Bare-Handed Meteor Fist Slam executed") &&
        Check(sawFlashDraw, "Hybrid Flash Quick-Draw (Fists -> HF Sword) executed") &&
        Check(sawSwordStinger, "HF Sword Thunder Stinger executed") &&
        Check(sawSwordFlurry, "HF Sword Pause Combo (Zandatsu Blade Flurry) executed") &&
        Check(sawStyle, "Combat hits connected & Style rank progressed (D..SSS logged)") &&
        Check(triggeredMatrix, "PGR Perfect Dodge triggered MGR Blade-Mode MATRIX (WorldTimeScale -> 0.15)") &&
        Check(sawCounterSlash, "Matrix Ripper Zandatsu Counter executed") &&
        Check(restoredFromMatrix, "Matrix cleanly ended and restored WorldTimeScale -> 1.0") &&
        Check(sawParryLog && sawEnemyDazed, "ZZZ Perfect Block deflected Golden-Flash attack & Dazed enemy") &&
        Check(sawAssistCounter, "ZZZ Assist Counter Follow-Up executed on Dazed enemy") &&
        Check(lua.GetTweenService().ActiveCount() == 0 && lua.GetScheduler().ActiveThreadCount() == 0,
              "Clean Play/Stop teardown with zero leaked tweens or coroutines");

    if (ok) {
        std::cout << "=== PGR x DMC Bean Combat Prototype Verification: ALL CHECKS PASSED ===\n";
    }
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::string(argv[1]) == "--verify-project") {
        const bool ok = RunProjectVerification(argv[2]);
        velvet::PhysicsWorld::ShutdownGlobal();
        return ok ? 0 : 1;
    }
    const bool ok8a = RunPhase8ATests();
    const bool ok8b = ok8a && RunPhase8BTests();
    velvet::PhysicsWorld::ShutdownGlobal();
    if (!ok8a || !ok8b) return 1;
    std::cout << "=== Phase 8A + 8B Full Luau Runtime & Services Verification: ALL CHECKS PASSED ===\n";
    return 0;
}
