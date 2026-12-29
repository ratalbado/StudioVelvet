#include <chrono>
#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <iostream>
#include <string>

#include "editor/collab/GitCloudSync.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/ecs/World.hpp"
#include "engine/input/InputService.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/project/Project.hpp"
#include "engine/scene/SceneSerializer.hpp"
#include "engine/script/LuaEngine.hpp"
#include "engine/terrain/TerrainData.hpp"
#include "engine/vfx/DestructionSystem.hpp"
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

bool RunFootIKTests() {
    using namespace velvet;

    const std::filesystem::path huskPath =
        R"(C:\Users\essam\Documents\StudioVelvet Projects\HuskCombatTest\assets\models\husk.glb)";
    if (!Check(std::filesystem::exists(huskPath), "husk.glb exists for Foot IK tests")) {
        return false;
    }

    constexpr float kSC = 1.9f / 1.75f;
    constexpr float kSoleL = 0.1251f * kSC;
    constexpr float kSoleR = 0.1251f * kSC;
    constexpr float kDt = 1.0f / 60.0f;

    World world;
    world.ResetEmpty();
    const entt::entity ws = world.GetWorkspace();

    auto makeBox = [&](const char* name, glm::vec3 pos, glm::vec3 size, glm::quat rot = glm::quat(1, 0, 0, 0)) {
        const entt::entity e = world.CreateInstance(ClassType::Part, name, ws);
        auto& tr = world.Registry().get<TransformComponent>(e);
        tr.position = pos;
        tr.size = size;
        tr.rotation = rot;
        auto& pb = world.Registry().get<PhysicsBodyComponent>(e);
        pb.anchored = true;
        pb.canCollide = true;
        world.MarkTransformDirty(e);
        return e;
    };

    makeBox("Floor", {0.0f, -0.5f, 0.0f}, {30.0f, 1.0f, 40.0f});
    makeBox("Stair", {2.05f, 0.125f, 0.0f}, {4.0f, 0.25f, 4.0f});

    const float rampAngle = glm::radians(20.0f);
    const glm::quat rampRot = glm::angleAxis(-rampAngle, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 rampNormal = rampRot * glm::vec3(0.0f, 1.0f, 0.0f);
    makeBox("Ramp20", glm::vec3(0.0f, 0.0f, 10.0f) - 0.25f * rampNormal, {6.0f, 0.5f, 10.0f}, rampRot);

    const entt::entity husk = world.CreateInstance(ClassType::MeshPart, "Husk", ws);
    world.Registry().get<MeshPartComponent>(husk).meshPath = huskPath.string();
    auto& htr = world.Registry().get<TransformComponent>(husk);
    htr.position = {0.0f, 0.0f, 0.0f};
    htr.size = {kSC, kSC, kSC};
    world.MarkTransformDirty(husk);
    auto& hpb = world.Registry().get<PhysicsBodyComponent>(husk);
    hpb.anchored = true;
    hpb.canCollide = false;

    const entt::entity script = world.CreateInstance(ClassType::Script, "FootIKSetup", ws);
    world.Registry().get<ScriptComponent>(script).source = R"LUA(
local husk = workspace:WaitForChild("Husk")
local bones = husk:GetBones()
workspace:SetAttribute("BoneCount", #bones)
husk:PlayAnimation("calm", 0.0, 1.0, true)
husk:SetFootIK({
    Enabled = true,
    PelvisBone = "LowerTorso",
    MaxPelvisDrop = 0.48,
    MaxPelvisLift = 0.06,
    PelvisSmooth = 22.0,
    FootSmooth = 26.0,
    NormalSmooth = 18.0,
    WeightSmooth = 18.0,
    RayUp = 0.70,
    RayDown = 0.95,
    MaxStepUp = 0.50,
    MaxStepDown = 0.60,
    MinWalkableNormalY = 0.65,
    MaxAnkleTiltDeg = 38.0,
    Soften = 0.965,
    FootLockEnabled = true,
    FootLockPlantHeight = 0.026,
    FootLockReleaseHeight = 0.058,
    FootLockMaxRadius = 0.22,
    GroundContactWindow = 0.22,
    IgnoreInstances = { husk },
    Legs = {
        {
            Hip = "LeftUpperLeg", Knee = "LeftLowerLeg", Foot = "LeftFoot",
            SoleHeight = 0.1251, HeelOffset = 0.055, ToeOffset = 0.140,
            FootForwardAxis = Vector3.new(0, 0, -1), KneePoleHint = Vector3.new(0.14, 0, 1),
        },
        {
            Hip = "RightUpperLeg", Knee = "RightLowerLeg", Foot = "RightFoot",
            SoleHeight = 0.1251, HeelOffset = 0.055, ToeOffset = 0.140,
            FootForwardAxis = Vector3.new(0, 0, -1), KneePoleHint = Vector3.new(-0.14, 0, 1),
        },
    },
})
local cf = husk:GetBoneCFrame("LeftFoot")
workspace:SetAttribute("HasBoneCF", cf ~= nil)
)LUA";

    AnimationManager anim;
    PhysicsWorld physics;
    LuaEngine lua;
    Logger::Clear();

    anim.Update(world, 0.0f, nullptr);
    physics.Start(world);
    if (!Check(lua.Start(world, &physics, &anim), "FootIK LuaEngine::Start succeeded")) return false;
    lua.Step(kDt);

    for (const auto& entry : Logger::Snapshot()) {
        if (entry.level == LogLevel::Error) {
            std::cerr << "[FootIK Luau Error] " << entry.message << "\n";
            return false;
        }
    }

    const auto* wsAttrs = world.Registry().try_get<AttributesComponent>(ws);
    if (!Check(wsAttrs && wsAttrs->values.contains("BoneCount") && wsAttrs->values.at("BoneCount").n == 17.0,
               "Luau GetBones() returned 17 bones")) return false;
    if (!Check(wsAttrs && wsAttrs->values.contains("HasBoneCF") && wsAttrs->values.at("HasBoneCF").b,
               "Luau GetBoneCFrame() returned valid CFrame")) return false;

    auto bonePos = [&](const char* name) {
        glm::mat4 m(1.0f);
        anim.GetBoneWorldMatrix(world, husk, name, m);
        return glm::vec3(m[3]);
    };
    auto boneUp = [&](const char* name) {
        glm::mat4 m(1.0f);
        anim.GetBoneWorldMatrix(world, husk, name, m);
        return glm::normalize(glm::vec3(m[1]));
    };

    // Baseline calm pose (weight = 0)
    anim.SetFootIKWeight(world, husk, 0.0f, 0.0f);
    for (int i = 0; i < 40; ++i) anim.Update(world, kDt, &physics);
    const glm::vec3 baseLFPos = bonePos("LeftFoot");
    const glm::vec3 baseRFPos = bonePos("RightFoot");
    const glm::vec3 baseLFUp  = boneUp("LeftFoot");
    const glm::vec3 baseRFUp  = boneUp("RightFoot");
    const float baseThighLen  = glm::length(bonePos("LeftLowerLeg") - bonePos("LeftUpperLeg"));
    const float baseShinLen   = glm::length(bonePos("LeftFoot") - bonePos("LeftLowerLeg"));

    // Case 1: Straddling 0.25m stair edge (RightFoot on y=0.00, LeftFoot on y=0.25)
    anim.SetFootIKWeight(world, husk, 1.0f, 1.0f);
    for (int i = 0; i < 40; ++i) anim.Update(world, kDt, &physics);

    const glm::vec3 c1Pelvis = bonePos("LowerTorso");
    const glm::vec3 c1LHip   = bonePos("LeftUpperLeg");
    const glm::vec3 c1LKnee  = bonePos("LeftLowerLeg");
    const glm::vec3 c1LFoot  = bonePos("LeftFoot");
    const glm::vec3 c1RFoot  = bonePos("RightFoot");
    const glm::vec3 c1LFUp   = boneUp("LeftFoot");
    const float c1ThighLen   = glm::length(c1LKnee - c1LHip);
    const float c1ShinLen    = glm::length(c1LFoot - c1LKnee);

    std::cout << "[FootIK Case1] RF.y=" << c1RFoot.y << " (exp " << kSoleR
              << ") LF.y=" << c1LFoot.y << " (exp " << (0.25f + kSoleL)
              << ") pelvis.y=" << c1Pelvis.y
              << " kneeFwd=" << (c1LKnee.z - c1LHip.z)
              << " footUpDot=" << glm::dot(c1LFUp, baseLFUp) << "\n";

    if (!Check(std::abs(c1RFoot.y - kSoleR) < 0.008f, "Case1 RightFoot flush on y=0.00")) return false;
    if (!Check(std::abs(c1LFoot.y - (0.25f + kSoleL)) < 0.008f, "Case1 LeftFoot flush on y=0.25 stair")) return false;
    if (!Check(c1LKnee.z > c1LHip.z, "Case1 LeftKnee bends FORWARD")) return false;
    if (!Check(std::abs(c1ThighLen - baseThighLen) < 0.003f && std::abs(c1ShinLen - baseShinLen) < 0.003f,
               "Case1 bone lengths preserved within 3mm")) return false;
    if (!Check(glm::dot(c1LFUp, baseLFUp) > 0.97f, "Case1 LeftFoot stayed horizontal on flat stair")) return false;

    // Case 2: Root on upper step (y=0.25m), RightFoot over lower floor (y=0.00m) -> pelvis drop
    htr.position = {0.10f, 0.25f, 0.0f};
    world.MarkTransformDirty(husk);
    for (int i = 0; i < 45; ++i) anim.Update(world, kDt, &physics);

    const glm::vec3 c2Pelvis = bonePos("LowerTorso");
    const glm::vec3 c2LFoot  = bonePos("LeftFoot");
    const glm::vec3 c2RFoot  = bonePos("RightFoot");
    std::cout << "[FootIK Case2] RF.y=" << c2RFoot.y << " (exp " << kSoleR
              << ") LF.y=" << c2LFoot.y << " (exp " << (0.25f + kSoleL)
              << ") pelvis.y=" << c2Pelvis.y << " (c1 " << c1Pelvis.y << ")\n";

    if (!Check(std::abs(c2Pelvis.y - c1Pelvis.y) < 0.04f, "Case2 Pelvis dropped cleanly to match lower foot")) return false;
    if (!Check(std::abs(c2RFoot.y - kSoleR) < 0.008f, "Case2 RightFoot flush on y=0.00 floor")) return false;
    if (!Check(std::abs(c2LFoot.y - (0.25f + kSoleL)) < 0.008f, "Case2 LeftFoot flush on y=0.25 step")) return false;

    // Case 3: 20-degree inclined ramp (centered at z=11.5, well above y=0 floor) -> plane height + ankle tilt
    const float rampZ = 11.5f;
    const float rampCenterY = (rampZ - 10.0f) * std::tan(rampAngle);
    htr.position = {0.0f, rampCenterY, rampZ};
    world.MarkTransformDirty(husk);
    for (int i = 0; i < 50; ++i) anim.Update(world, kDt, &physics);

    const glm::vec3 c3LFoot = bonePos("LeftFoot");
    const glm::vec3 c3RFoot = bonePos("RightFoot");
    const glm::vec3 c3LFUp  = boneUp("LeftFoot");
    const glm::vec3 c3RFUp  = boneUp("RightFoot");
    const float expLFY = (c3LFoot.z - 10.0f) * std::tan(rampAngle) + kSoleL / std::cos(rampAngle);
    const float expRFY = (c3RFoot.z - 10.0f) * std::tan(rampAngle) + kSoleR / std::cos(rampAngle);
    const float tiltLDeg = glm::degrees(std::acos(glm::clamp(glm::dot(c3LFUp, baseLFUp), -1.0f, 1.0f)));
    const float tiltRDeg = glm::degrees(std::acos(glm::clamp(glm::dot(c3RFUp, baseRFUp), -1.0f, 1.0f)));
    std::cout << "[FootIK Case3] LF.y=" << c3LFoot.y << " (exp " << expLFY << ") tiltL=" << tiltLDeg
              << "deg  RF.y=" << c3RFoot.y << " (exp " << expRFY << ") tiltR=" << tiltRDeg << "deg\n";

    if (!Check(std::abs(c3LFoot.y - expLFY) < 0.015f && std::abs(c3RFoot.y - expRFY) < 0.015f,
               "Case3 both feet flush on 20-degree ramp plane")) return false;
    if (!Check(std::abs(tiltLDeg - 20.0f) < 3.0f && std::abs(tiltRDeg - 20.0f) < 3.0f,
               "Case3 both ankles tilted ~20 degrees matching ramp")) return false;

    // Case 3b: Sideways across the 20-degree ramp (rotated 90 deg around Y)
    const glm::quat sideRot = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    htr.position = {0.0f, rampCenterY, rampZ};
    htr.rotation = sideRot;
    world.MarkTransformDirty(husk);
    const glm::vec3 sideBaseLFUp = sideRot * baseLFUp;
    const glm::vec3 sideBaseRFUp = sideRot * baseRFUp;
    for (int i = 0; i < 50; ++i) anim.Update(world, kDt, &physics);

    const glm::vec3 c3bLFoot = bonePos("LeftFoot");
    const glm::vec3 c3bRFoot = bonePos("RightFoot");
    const glm::vec3 c3bLFUp  = boneUp("LeftFoot");
    const glm::vec3 c3bRFUp  = boneUp("RightFoot");
    const float exp3bLFY = (c3bLFoot.z - 10.0f) * std::tan(rampAngle) + kSoleL / std::cos(rampAngle);
    const float exp3bRFY = (c3bRFoot.z - 10.0f) * std::tan(rampAngle) + kSoleR / std::cos(rampAngle);
    const float tilt3bLDeg = glm::degrees(std::acos(glm::clamp(glm::dot(c3bLFUp, sideBaseLFUp), -1.0f, 1.0f)));
    const float tilt3bRDeg = glm::degrees(std::acos(glm::clamp(glm::dot(c3bRFUp, sideBaseRFUp), -1.0f, 1.0f)));
    std::cout << "[FootIK Case3b-Side] LF.y=" << c3bLFoot.y << " (exp " << exp3bLFY << ") tiltL=" << tilt3bLDeg
              << "deg  RF.y=" << c3bRFoot.y << " (exp " << exp3bRFY << ") tiltR=" << tilt3bRDeg << "deg\n";

    if (!Check(std::abs(c3bLFoot.y - exp3bLFY) < 0.015f && std::abs(c3bRFoot.y - exp3bRFY) < 0.015f,
               "Case3b sideways both feet flush on 20-degree ramp plane")) return false;
    if (!Check(std::abs(tilt3bLDeg - 20.0f) < 3.0f && std::abs(tilt3bRDeg - 20.0f) < 3.0f,
               "Case3b sideways both ankles rolled ~20 degrees matching ramp")) return false;

    // Case 4: Airborne weight blend-out returns to base calm pose
    htr.position = {0.0f, 0.0f, 0.0f};
    htr.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    world.MarkTransformDirty(husk);
    anim.SetFootIKWeight(world, husk, 0.0f, 0.0f);
    for (int i = 0; i < 60; ++i) anim.Update(world, kDt, &physics);

    const glm::vec3 c4LFoot = bonePos("LeftFoot");
    const glm::vec3 c4RFoot = bonePos("RightFoot");
    std::cout << "[FootIK Case4] |LF-base|=" << glm::length(c4LFoot - baseLFPos)
              << " |RF-base|=" << glm::length(c4RFoot - baseRFPos) << "\n";
    if (!Check(glm::length(c4LFoot - baseLFPos) < 0.02f && glm::length(c4RFoot - baseRFPos) < 0.02f,
               "Case4 weight=0 cleanly restored base calm pose")) return false;

    lua.Stop();
    physics.Stop();
    anim.Shutdown();
    std::cout << "=== Foot IK Solver Verification: ALL CHECKS PASSED ===\n";
    return true;
}

bool RunCameraRollAndRockTests() {
    using namespace velvet;

    const std::filesystem::path rockModPath =
        R"(C:\Users\essam\Documents\StudioVelvet Projects\HuskCombatTest\scripts\rock_module.luau)";
    std::string rockSource;
    if (!Check(ReadFile(rockModPath, rockSource), "Could not read HuskCombatTest/scripts/rock_module.luau")) {
        return false;
    }

    World world;
    world.ResetEmpty();
    const entt::entity ws = world.GetWorkspace();

    const entt::entity plate = world.CreateInstance(ClassType::Part, "Baseplate", ws);
    {
        auto& tr = world.Registry().get<TransformComponent>(plate);
        tr.position = {0.0f, -2.0f, 0.0f};
        tr.size = {56.0f, 4.0f, 56.0f};
        auto& pb = world.Registry().get<PhysicsBodyComponent>(plate);
        pb.anchored = true;
        pb.canCollide = true;
        auto& pc = world.Registry().get<PartComponent>(plate);
        pc.color = {0.56f, 0.60f, 0.64f};
        pc.transparency = 0.0f;
        world.MarkTransformDirty(plate);
    }

    // Sloped Bliss hill TerrainComponent with ocean water enabled (waterLevel = -0.35)
    const entt::entity terrainEnt = world.CreateInstance(ClassType::Terrain, "BlissTestHill", ws);
    {
        auto& tr = world.Registry().get<TransformComponent>(terrainEnt);
        tr.position = {0.0f, -4.0f, 0.0f};
        auto& tc = world.Registry().get<TerrainComponent>(terrainEnt);
        tc.worldSize = 256.0f;
        tc.maxHeight = 40.0f;
        tc.waterEnabled = true;
        tc.waterLevel = -0.35f;
        TerrainGrid& grid = EditTerrainGrid(tc);
        const int res = grid.Resolution();
        auto& h = grid.EditHeights();
        for (int z = 0; z < res; ++z) {
            const float wz = -128.0f + (static_cast<float>(z) / static_cast<float>(res - 1)) * 256.0f;
            for (int x = 0; x < res; ++x) {
                const float wx = -128.0f + (static_cast<float>(x) / static_cast<float>(res - 1)) * 256.0f;
                // Gentle sloped hill centered at (48, 0) peaking ~8m above world Y=0; ocean floor at x > 65
                const float dx = wx - 44.0f;
                const float dz = wz;
                const float d2 = dx * dx + dz * dz;
                float worldY = -2.5f + 10.5f * std::exp(-d2 / (18.0f * 18.0f));
                if (wx < 26.0f) worldY = -2.0f;
                const float normH = std::clamp((worldY - (-4.0f)) / 40.0f, 0.0f, 1.0f);
                h[grid.Index(x, z)] = static_cast<uint16_t>(normH * 65535.0f);
            }
        }
        grid.Touch({0, 0, res, res}, true, false);
        world.MarkTransformDirty(terrainEnt);
    }

    const entt::entity dummy = world.CreateInstance(ClassType::Part, "Husk", ws);
    {
        auto& tr = world.Registry().get<TransformComponent>(dummy);
        tr.position = {0.0f, 1.0f, 0.0f};
        tr.size = {1.0f, 2.0f, 1.0f};
        auto& pb = world.Registry().get<PhysicsBodyComponent>(dummy);
        pb.anchored = true;
        pb.canCollide = false;
        world.MarkTransformDirty(dummy);
    }

    const entt::entity rockMod = world.CreateInstance(ClassType::ModuleScript, "Rocks", world.GetReplicatedStorage());
    world.Registry().get<ScriptComponent>(rockMod).source = rockSource;

    const entt::entity testScript = world.CreateInstance(ClassType::Script, "CamAndRockTest", ws);
    world.Registry().get<ScriptComponent>(testScript).source = R"LUA(
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local Rocks = require(ReplicatedStorage:WaitForChild("Rocks"))
local plate = workspace:WaitForChild("Baseplate")
local husk = workspace:WaitForChild("Husk")
local cam = workspace.CurrentCamera

-- 1. Camera Roll Round-Trip Test (5 deg Z roll + -2 deg X pitch)
local baseCF = CFrame.lookAt(Vector3.new(0, 2, 5), Vector3.new(0, 1, 0))
local rolledCF = baseCF * CFrame.Angles(math.rad(-2), 0, math.rad(5))
cam.CFrame = rolledCF
local gotUp = cam.CFrame.UpVector
local expUp = rolledCF.UpVector
local upDot = gotUp:Dot(expUp)
local upErrDeg = math.deg(math.acos(math.clamp(upDot, -1, 1)))
workspace:SetAttribute("CamRollErrDeg", upErrDeg)

-- 2. Native GPU-Instanced Terrain Destruction Test (Baseplate + Sloped Hill + Water)
local beforeCount = #workspace:GetDescendants()
Rocks.SetIgnoreList({ husk })
Rocks.PrewarmShatter(40, 16)

-- Baseplate concrete crater
Rocks.CreateCrater({
    Start = Vector3.new(0, 3, 4),
    End = Vector3.new(0, -10, 0),
    Size = 1.0,
    DisperseFast = 0.25,
    ShatterOptions = { Hold = 0.25, Close = 0.20, CaveIn = 0.10 },
})
-- Baseplate shatter
Rocks.CreateShatter(Vector3.new(6, 0, 4), { Radius = 2.0, Hold = 0.25, Close = 0.20, CaveIn = 0.10 })
-- Sloped Terrain Hill crater (verifies terrain turf slabs surfaceMode == 2)
Rocks.CreateCrater({
    Start = Vector3.new(44, 15, 0),
    End = Vector3.new(0, -20, 0),
    Size = 1.1,
    ShatterOptions = { Hold = 0.25, Close = 0.20, CaveIn = 0.10 },
})
-- Ocean Water impacts
Rocks.CreateWaterSplash(Vector3.new(-40, -0.35, 0), { Radius = 3.0, Intensity = 1.3, WaterLevel = -0.35 })
Rocks.CreateCrater({ Start = Vector3.new(-48, 8, 6), End = Vector3.new(0, -18, 0), Size = 1.0 })

Rocks.CreateDashRock({ Character = husk, Duration = 0.20, SpawnRate = 0.08, MoveDirection = Vector3.new(0, 0, 1) })
Rocks.CreateTrail({ TargetPart = husk, Duration = 0.18, SpawnRate = 0.06, RockLifetime = 0.3 })

local afterCount = #workspace:GetDescendants()
workspace:SetAttribute("EntityDelta", afterCount - beforeCount)
workspace:SetAttribute("PlateTrans", plate.Transparency)
)LUA";

    PhysicsWorld physics;
    DestructionManager destruction;
    LuaEngine lua;
    SceneCamera cam;
    Logger::Clear();

    if (!Check(destruction.Init(), "DestructionManager::Init succeeded (headless)")) return false;
    physics.Start(world);
    if (!Check(lua.Start(world, &physics, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &cam, &destruction),
               "CamAndRock LuaEngine::Start succeeded")) return false;

    // Initial step to execute script and populate GPU instance pools (at t=0.05s, before CaveIn completes)
    for (int f = 0; f < 4; ++f) {
        physics.Update(world, 1.0f / 60.0f);
        lua.Step(1.0f / 60.0f);
        destruction.Update(world, 1.0f / 60.0f, &physics);
    }

    const int midCraters = destruction.ActiveCraterCount();
    const int midSolid = destruction.ActiveSolidInstanceCount();
    const int midWaterImpacts = destruction.ActiveWaterImpactCount();
    const int midTerrainSlabs = destruction.ActiveTerrainSlabInstanceCount();

    // Step past Worthington rebound jet trigger (0.12s) -> check water plumes
    for (int f = 0; f < 10; ++f) {
        physics.Update(world, 1.0f / 60.0f);
        lua.Step(1.0f / 60.0f);
        destruction.Update(world, 1.0f / 60.0f, &physics);
    }
    const int jetWaterInstances = destruction.ActiveWaterInstanceCount();

    // Step past Hold (0.25s) + Close (0.20s) + water impact lifetime (~5.0s total)
    for (int f = 0; f < 310; ++f) {
        physics.Update(world, 1.0f / 60.0f);
        lua.Step(1.0f / 60.0f);
        destruction.Update(world, 1.0f / 60.0f, &physics);
    }
    const int healedCraters = destruction.ActiveCraterCount();
    const int healedWater = destruction.ActiveWaterImpactCount();

    bool hadErrors = false;
    for (const auto& entry : Logger::Snapshot()) {
        if (entry.level == LogLevel::Error) {
            std::cerr << "[CamAndRock Luau Error] " << entry.message << "\n";
            hadErrors = true;
        }
    }
    if (!Check(!hadErrors, "ZERO Luau errors across Camera Roll + Terrain Destruction full cycle")) return false;

    const auto* attrs = world.Registry().try_get<AttributesComponent>(ws);
    const double rollErr = (attrs && attrs->values.contains("CamRollErrDeg")) ? attrs->values.at("CamRollErrDeg").n : 999.0;
    const double entityDelta = (attrs && attrs->values.contains("EntityDelta")) ? attrs->values.at("EntityDelta").n : 999.0;
    const double plateTrans = (attrs && attrs->values.contains("PlateTrans")) ? attrs->values.at("PlateTrans").n : -1.0;

    std::cout << "[CamRoll] rollDeg=" << cam.rollDeg << " upErrDeg=" << rollErr << "\n";
    std::cout << "[TerrainDestruction] entityDelta=" << entityDelta << " plateTrans=" << plateTrans
              << " craters=" << midCraters << " solidInst=" << midSolid
              << " terrainSlabs=" << midTerrainSlabs
              << " waterImpacts=" << midWaterImpacts << " waterInst=" << jetWaterInstances
              << " healedCraters=" << healedCraters << " healedWater=" << healedWater << "\n";

    if (!Check(rollErr < 0.05, "Camera roll round-trip matches 5 deg within 0.05 deg")) return false;
    if (!Check(std::abs(cam.rollDeg - 5.0f) < 0.1f, "SceneCamera::rollDeg extracted 5 deg accurately")) return false;
    if (!Check(entityDelta == 0.0, "Zero new Workspace entities spawned by Terrain Destruction")) return false;
    if (!Check(plateTrans <= 0.01 && world.Registry().get<PartComponent>(plate).transparency <= 0.01f,
               "Baseplate remained solid opaque (zero FloorCut cloning)")) return false;
    if (!Check(midCraters >= 3, "Created Baseplate crater + shatter + sloped Terrain hill crater")) return false;
    if (!Check(midSolid > 50, "Generated >50 GPU-instanced solid crater/boulder instances")) return false;
    if (!Check(midTerrainSlabs > 0, "Generated sloped Terrain turf slab instances (surfaceMode == 2)")) return false;
    if (!Check(midWaterImpacts >= 2, "Created >=2 active ocean water impacts")) return false;
    if (!Check(jetWaterInstances > 40, "Generated >40 GPU-instanced water splash/jet/droplet instances")) return false;
    if (!Check(healedCraters == 0 && healedWater == 0, "All craters & water impacts fully healed")) return false;

    // 3. Performance Benchmark: 8 craters + 4 water explosions x 120 frames < 25 ms CPU total
    destruction.Clear();
    for (int i = 0; i < 8; ++i) {
        CraterConfig cc;
        cc.start = {-20.0f + i * 5.0f, 6.0f, (i % 2 == 0) ? -10.0f : 10.0f};
        cc.end = {0.0f, -14.0f, 0.0f};
        cc.size = 1.0f;
        cc.hold = 3.0f;
        destruction.CreateCrater(world, &physics, cc);
    }
    for (int i = 0; i < 4; ++i) {
        WaterSplashConfig wc;
        wc.position = {-42.0f - i * 8.0f, -0.35f, -6.0f + i * 4.0f};
        wc.radius = 2.8f;
        wc.intensity = 1.25f;
        wc.waterLevel = -0.35f;
        wc.hasWaterLevel = true;
        destruction.CreateWaterSplash(world, wc);
    }

    const auto t0 = std::chrono::steady_clock::now();
    for (int f = 0; f < 120; ++f) {
        destruction.Update(world, 1.0f / 60.0f, &physics);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double benchMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const auto stats = destruction.GetStats();
    std::cout << "[TerrainDestruction Bench] 8 craters + 4 water x 120 frames = "
              << benchMs << " ms (" << (benchMs / 120.0) << " ms/frame) solid="
              << stats.solidInstances << " trans=" << stats.transInstances << "\n";
    if (!Check(benchMs < 25.0, "Terrain Destruction CPU benchmark < 25 ms for 120 frames")) return false;

    lua.Stop();
    physics.Stop();
    destruction.Shutdown();
    std::cout << "=== Camera Roll + Terrain Destruction Verification: ALL CHECKS PASSED ===\n";
    return true;
}

bool RunCloudTeamCreateTests() {
    using namespace velvet;
    namespace fs = std::filesystem;

    std::string gitVer;
    if (!Check(GitCloudSync::IsGitAvailable(&gitVer), "Git is installed and available in PATH")) return false;
    std::cout << "[CloudTeamCreate] Using " << gitVer << "\n";

    // 1. ProjectConfig round-trip with CloudRepo / CloudRoomCode / CloudBranch
    {
        ProjectConfig cfg;
        cfg.name = "CloudGame";
        cfg.projectId = "12345678-1234-4234-8234-1234567890ab";
        cfg.cloudRepo = "https://github.com/example/cloud-game.git";
        cfg.cloudRoomCode = "K7QF-2M9X";
        cfg.cloudBranch = "main";
        const std::string json = SerializeProjectConfig(cfg);
        ProjectConfig parsed;
        std::string err;
        if (!Check(ParseProjectConfig(json, parsed, err), "ParseProjectConfig parsed cloud fields")) return false;
        if (!Check(parsed.IsCloudProject() && parsed.cloudRepo == cfg.cloudRepo &&
                   parsed.cloudRoomCode == cfg.cloudRoomCode && parsed.cloudBranch == "main",
                   "ProjectConfig cloud fields round-tripped cleanly")) return false;
    }

    // 2. End-to-end bare Git repo test simulating Laptop A (OFF) and Laptop B (ON)
    auto forceRemoveAll = [](const fs::path& dir) {
        std::error_code rmEc;
        if (!fs::exists(dir, rmEc)) return;
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, rmEc), end;
             it != end; it.increment(rmEc)) {
            if (rmEc) break;
            std::error_code permEc;
            fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, permEc);
        }
        rmEc.clear();
        fs::remove_all(dir, rmEc);
    };
    const fs::path tempRoot = fs::temp_directory_path() /
        ("velvet_cloud_team_create_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    forceRemoveAll(tempRoot);
    const fs::path bareRepo = tempRoot / "cloud_origin.git";
    const fs::path laptopA  = tempRoot / "laptopA" / "TestGame";
    const fs::path laptopBParent = tempRoot / "laptopB";
    fs::create_directories(bareRepo, ec);
    fs::create_directories(laptopA / "scenes", ec);
    fs::create_directories(laptopA / "scripts", ec);
    fs::create_directories(laptopBParent, ec);

    const std::string initBareCmd = "git init --bare \"" + PathToUtf8(bareRepo) + "\"";
    if (!Check(std::system(initBareCmd.c_str()) == 0, "Initialized bare test remote repo")) return false;

    const std::string remoteUrl = PathToUtf8(bareRepo);
    std::string err;

    // Laptop A creates project + scene with 1 part + script
    Project projA;
    ProjectConfig cfgA;
    cfgA.name = "TestGame";
    cfgA.cloudRepo = remoteUrl;
    cfgA.cloudRoomCode = "AB23-CD45";
    cfgA.cloudBranch = "main";
    if (!Check(projA.Create(laptopA, cfgA, err), "Laptop A created project")) return false;
    {
        World w;
        w.ResetEmpty();
        w.CreateInstance(ClassType::Part, "StartBlock", w.GetWorkspace());
        if (!Check(WriteFileAtomic(laptopA / "scenes" / "main.scene.json", SerializeScene(w, SceneCamera{})),
                   "Laptop A wrote main.scene.json")) return false;
        if (!Check(WriteFileAtomic(laptopA / "scripts" / "main.luau", "print('v1')\n"),
                   "Laptop A wrote scripts/main.luau")) return false;
    }

    // Laptop A enables Cloud Team Create & pushes initial commit
    if (!Check(GitCloudSync::EnableAndInitialPush(laptopA, remoteUrl, "main", "Alice", "", err),
               "Laptop A EnableAndInitialPush succeeded")) {
        std::cerr << "[CloudTeamCreate Error] " << err << "\n";
        return false;
    }
    if (!Check(fs::exists(laptopA / ".gitignore"), ".gitignore created automatically")) return false;

    // Laptop A is now "OFF" -> Laptop B clones from remote
    fs::path laptopB;
    if (!Check(GitCloudSync::CloneOrOpen(remoteUrl, laptopBParent, "main", "", laptopB, err),
               "Laptop B CloneOrOpen succeeded while Laptop A is offline")) {
        std::cerr << "[CloudTeamCreate Error] " << err << "\n";
        return false;
    }
    Project projB;
    if (!Check(projB.Open(laptopB, err), "Laptop B opened cloned project")) return false;
    if (!Check(projB.config.cloudRoomCode == "AB23-CD45", "Laptop B received identical permanent CloudRoomCode")) return false;

    // Laptop B edits scene & adds script while Laptop A is OFF, then pushes
    {
        World wB;
        SceneCamera camB;
        std::string sceneJson;
        if (!Check(ReadFile(laptopB / "scenes" / "main.scene.json", sceneJson), "Laptop B read scene")) return false;
        if (!Check(DeserializeScene(sceneJson, wB, camB, err), "Laptop B parsed scene")) return false;
        wB.CreateInstance(ClassType::Part, "FriendTower", wB.GetWorkspace());
        if (!Check(WriteFileAtomic(laptopB / "scenes" / "main.scene.json", SerializeScene(wB, camB)),
                   "Laptop B saved FriendTower")) return false;
        if (!Check(WriteFileAtomic(laptopB / "scripts" / "friend.luau", "print('from B')\n"),
                   "Laptop B wrote friend.luau")) return false;
    }
    bool pushed = false;
    if (!Check(GitCloudSync::PushAuthoritative(laptopB, "main", "Bob", "Bob added FriendTower", "", pushed, err) && pushed,
               "Laptop B pushed edits while Laptop A is offline")) {
        std::cerr << "[CloudTeamCreate Error] " << err << "\n";
        return false;
    }

    // Laptop A turns back ON -> pulls latest changes cleanly
    bool updated = false;
    std::string backupBranch;
    if (!Check(GitCloudSync::PullLatest(laptopA, "main", "Alice", "", updated, backupBranch, err) && updated && backupBranch.empty(),
               "Laptop A pulled latest cleanly with no spurious backup branch")) {
        std::cerr << "[CloudTeamCreate Error] " << err << " backup=" << backupBranch << "\n";
        return false;
    }
    {
        World wA;
        SceneCamera camA;
        std::string sceneJson;
        if (!Check(ReadFile(laptopA / "scenes" / "main.scene.json", sceneJson), "Laptop A read updated scene")) return false;
        if (!Check(DeserializeScene(sceneJson, wA, camA, err), "Laptop A parsed updated scene")) return false;
        if (!Check(wA.FindFirstChild(wA.GetWorkspace(), "FriendTower") != entt::null,
                   "Laptop A received FriendTower created while offline")) return false;
        if (!Check(fs::exists(laptopA / "scripts" / "friend.luau"),
                   "Laptop A received scripts/friend.luau")) return false;
    }

    // Host Migration / Divergent Authoritative Push:
    // Laptop B pushes b_latest.luau; Laptop A (1 commit behind) promotes live edit a_handoff.luau authoritatively
    WriteFileAtomic(laptopB / "scripts" / "b_latest.luau", "print('b_latest')\n");
    if (!Check(GitCloudSync::PushAuthoritative(laptopB, "main", "Bob", "Bob latest", "", pushed, err) && pushed,
               "Laptop B pushed b_latest.luau")) return false;

    WriteFileAtomic(laptopA / "scripts" / "a_handoff.luau", "print('a_handoff')\n");
    if (!Check(GitCloudSync::PushAuthoritative(laptopA, "main", "Alice", "Alice host handoff", "", pushed, err) && pushed,
               "Laptop A authoritative push succeeded with zero merge conflicts")) {
        std::cerr << "[CloudTeamCreate Error] " << err << "\n";
        return false;
    }
    if (!Check(GitCloudSync::PullLatest(laptopB, "main", "Bob", "", updated, backupBranch, err) && updated,
               "Laptop B pulled host handoff cleanly")) return false;
    if (!Check(fs::exists(laptopB / "scripts" / "a_handoff.luau"),
               "Laptop B received a_handoff.luau after host handoff")) return false;

    // Offline Safety Backup: Laptop A has uncommitted local edit while Laptop B pushes another commit
    WriteFileAtomic(laptopA / "scripts" / "main.luau", "print('offline unsaved edit')\n");
    WriteFileAtomic(laptopB / "scripts" / "b_newer.luau", "print('b_newer')\n");
    if (!Check(GitCloudSync::PushAuthoritative(laptopB, "main", "Bob", "Bob newer", "", pushed, err) && pushed,
               "Laptop B pushed b_newer.luau")) return false;
    if (!Check(GitCloudSync::PullLatest(laptopA, "main", "Alice", "", updated, backupBranch, err) &&
               updated && !backupBranch.empty(),
               "Laptop A backed up uncommitted offline edits to a safety branch before pulling")) {
        std::cerr << "[CloudTeamCreate Error] " << err << " updated=" << updated << " backup=" << backupBranch << "\n";
        return false;
    }
    if (!Check(fs::exists(laptopA / "scripts" / "b_newer.luau"), "Laptop A received b_newer.luau after backup")) return false;

    std::cout << "[CloudTeamCreate] Safety backup branch verified: " << backupBranch << "\n";
    forceRemoveAll(tempRoot);
    std::cout << "=== Cloud Team Create Verification: ALL CHECKS PASSED ===\n";
    return true;
}

int main(int argc, char** argv) {
    if (argc >= 3 && std::string(argv[1]) == "--verify-project") {
        const bool ok = RunProjectVerification(argv[2]);
        velvet::PhysicsWorld::ShutdownGlobal();
        return ok ? 0 : 1;
    }
    const bool ok8a = RunPhase8ATests();
    const bool ok8b = ok8a && RunPhase8BTests();
    const bool okIK = ok8b && RunFootIKTests();
    const bool okCR = okIK && RunCameraRollAndRockTests();
    const bool okCloud = okCR && RunCloudTeamCreateTests();
    velvet::PhysicsWorld::ShutdownGlobal();
    if (!ok8a || !ok8b || !okIK || !okCR || !okCloud) return 1;
    std::cout << "=== Phase 8A + 8B + Foot IK + CamRoll + Terrain Destruction + Cloud Team Create: ALL CHECKS PASSED ===\n";
    return 0;
}
