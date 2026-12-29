#include "editor/ProjectTemplates.hpp"
#include "engine/ecs/Materials.hpp"

#include "engine/audio/AudioEngine.hpp"
#include "engine/core/Paths.hpp"
#include "engine/project/AiContext.hpp"
#include "engine/ui/UiSystem.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr const char* kStarterScript = R"LUA(-- Runs once when you press Play (F5)
local RunService = game:GetService("RunService")

print("Hello from " .. script.Name .. "!")

RunService.Heartbeat:Connect(function(dt)
    -- Runs every frame. dt = seconds since the last frame.
end)
)LUA";

constexpr const char* kFollowCameraScript = R"LUA(-- Third-person camera that follows the hero.
-- WASD moves the hero (see HudCombatScript). TAB locks the mouse so it turns the camera.
local RunService       = game:GetService("RunService")
local UserInputService = game:GetService("UserInputService")

local camera = workspace.CurrentCamera
local hero   = workspace:FindFirstChild("AnimeHero")
if not hero then
    warn("FollowCamera: AnimeHero not found")
    return
end

local distance   = 9
local yaw, pitch = math.rad(35), math.rad(-16)

UserInputService.MouseMoved:Connect(function(dx, dy)
    if UserInputService.MouseBehavior == "LockCenter" then
        yaw -= dx * 0.008 -- Same speed the hero turns at
        pitch = math.clamp(pitch - dy * 0.005, math.rad(-70), math.rad(10))
    end
end)

RunService.Heartbeat:Connect(function()
    local focus = hero.Position + Vector3.new(0, 1.8, 0)
    local turn = CFrame.Angles(0, yaw, 0) * CFrame.Angles(pitch, 0, 0)
    local position = focus + turn * Vector3.new(0, 0, distance)
    camera.CFrame = CFrame.lookAt(Vector3.new(position.X, math.max(position.Y, 0.4), position.Z), focus)
end)
)LUA";

constexpr const char* kLauncherScript = R"LUA(-- Physics launcher
--   Left-click : launch a block from the camera
--   Space      : push every loose block upwards
--   R          : remove launched blocks
local UserInputService = game:GetService("UserInputService")

-- A Part weighs 1000 per cubic stud, and speed = impulse / weight
local LAUNCH_IMPULSE = 70000
local POP_IMPULSE = 30000
local MAX_SHOTS = 40

local shots = {}
local arena = workspace:FindFirstChild("Stack")

local function Launch()
    local view = workspace.CurrentCamera.CFrame
    local block = Instance.new("Part")
    block.Name = "Shot"
    block.Size = Vector3.new(1.2, 1.2, 1.2)
    block.Color = Color3.fromHSV(math.random(), 0.75, 1)
    block.CFrame = view + view.LookVector * 2
    block.Anchored = false
    block.Parent = workspace
    block:ApplyImpulse(view.LookVector * LAUNCH_IMPULSE)

    table.insert(shots, block)
    if #shots > MAX_SHOTS then
        table.remove(shots, 1):Destroy()
    end
end

UserInputService.InputBegan:Connect(function(input, gameProcessed)
    if gameProcessed then return end
    if input.UserInputType == Enum.UserInputType.MouseButton1 then
        Launch()
    elseif input.KeyCode == Enum.KeyCode.Space and arena then
        for _, block in arena:GetChildren() do
            block:ApplyImpulse(Vector3.new(0, POP_IMPULSE, 0))
        end
    elseif input.KeyCode == Enum.KeyCode.R then
        for _, block in shots do block:Destroy() end
        shots = {}
    end
end)

print("Left-click to launch blocks, Space to pop the stack, R to clean up.")
)LUA";

entt::entity AddPart(World& w, const char* name, entt::entity parent, glm::vec3 position, glm::vec3 size, glm::vec3 color, bool anchored) {
    const entt::entity e = w.CreateInstance(ClassType::Part, name, parent);
    auto& reg = w.Registry();
    auto& tr = reg.get<TransformComponent>(e);
    tr.position = position;
    tr.size = size;
    reg.get<PartComponent>(e).color = color;
    reg.get<PhysicsBodyComponent>(e).anchored = anchored;
    return e;
}

void AddScript(World& w, const char* name, const char* source) {
    const entt::entity e = w.CreateInstance(ClassType::Script, name, w.GetWorkspace());
    w.Registry().get<ScriptComponent>(e).source = source;
}

void PopulateAnimeScene(World& w) {
    w.PopulateDefaultScene();
    w.Registry().get<LightingComponent>(w.GetLighting()) = BuiltinLighting(0);
    AddScript(w, "FollowCamera", kFollowCameraScript);
    // Same effect as the preset file, so the inspector's Load button brings the original back
    const entt::entity hero = w.FindFirstChild(w.GetWorkspace(), "AnimeHero");
    const entt::entity slash = w.FindFirstChild(hero, "AnimeSlashVFX");
    w.Registry().get<VfxSystemComponent>(slash).presetPath = "assets/vfx/anime_slash.vfx.json";
}

// The "Natural" preset: afternoon sun, real sky light. Lighting Studio offers the others with one click.
void UseRealisticLight(World& w) { w.Registry().get<LightingComponent>(w.GetLighting()) = BuiltinLighting(7); }

void PopulatePhysicsScene(World& w, SceneCamera& camera) {
    w.ResetEmpty();
    const entt::entity ws = w.GetWorkspace();
    const glm::vec3 floor(0.30f, 0.34f, 0.42f), wall(0.45f, 0.50f, 0.60f);
    AddPart(w, "ArenaFloor", ws, {0, -0.5f, 0}, {60, 1, 60}, floor, true);
    AddPart(w, "WallNorth", ws, {0, 1.5f, -30.5f}, {62, 5, 1}, wall, true);
    AddPart(w, "WallSouth", ws, {0, 1.5f, 30.5f}, {62, 5, 1}, wall, true);
    AddPart(w, "WallWest", ws, {-30.5f, 1.5f, 0}, {1, 5, 60}, wall, true);
    AddPart(w, "WallEast", ws, {30.5f, 1.5f, 0}, {1, 5, 60}, wall, true);

    const entt::entity ramp = AddPart(w, "Ramp", ws, {-13, 1.4f, -6}, {6, 0.6f, 12}, {0.95f, 0.72f, 0.30f}, true);
    w.Registry().get<TransformComponent>(ramp).SetEulerDegrees({18.0f, 0.0f, 0.0f});

    // A block wall and a pyramid, all loose
    const entt::entity stack = w.CreateInstance(ClassType::Folder, "Stack", ws);
    const glm::vec3 colors[] = {{0.95f, 0.42f, 0.42f}, {0.98f, 0.75f, 0.35f}, {0.45f, 0.82f, 0.55f}, {0.42f, 0.68f, 0.96f}, {0.72f, 0.55f, 0.95f}};
    constexpr float kBlock = 1.5f;
    for (int row = 0; row < 5; ++row) {
        const glm::vec3 color = colors[row];
        for (int i = 0; i < 6; ++i) {
            AddPart(w, "Block", stack, {(static_cast<float>(i) - 2.5f) * kBlock, (static_cast<float>(row) + 0.5f) * kBlock, -6}, glm::vec3(kBlock), color, false);
        }
        const int width = 5 - row;
        for (int x = 0; x < width; ++x) for (int z = 0; z < width; ++z) {
            const float offset = static_cast<float>(width - 1) * 0.5f;
            AddPart(w, "Block", stack, {13 + (static_cast<float>(x) - offset) * kBlock, (static_cast<float>(row) + 0.5f) * kBlock, -4 + (static_cast<float>(z) - offset) * kBlock}, glm::vec3(kBlock), color, false);
        }
    }
    UseRealisticLight(w);
    AddScript(w, "Launcher", kLauncherScript);
    w.UpdateTransforms();
    camera.position = {0.0f, 7.0f, 17.0f};
    camera.yawDeg = -90.0f;
    camera.pitchDeg = -14.0f;
}

} // namespace

void PopulateBaseplateScene(World& w) {
    w.ResetEmpty();
    const entt::entity baseplate = AddPart(w, "Baseplate", w.GetWorkspace(), {0, -0.5f, 0}, {80, 1, 80}, Rgb(0x5d7d38), true);
    w.Registry().get<PartComponent>(baseplate).locked = true;
    w.Registry().get<PartComponent>(baseplate).receiveCaustics = false;
    ApplyMaterial(w.Registry().get<PartComponent>(baseplate), FindMaterial("Grass"));
    UseRealisticLight(w);
    AddScript(w, "Main", kStarterScript);
    w.UpdateTransforms();
}

bool CreateProject(Project& project, const fs::path& folder, const std::string& name,
                   const ProjectTemplateInfo& info, std::string& error)
{
    std::error_code ec;
    if (fs::exists(folder, ec) && !(fs::is_directory(folder, ec) && fs::is_empty(folder, ec))) {
        error = "That folder already has files in it. Pick another name or folder.";
        return false;
    }

    ProjectConfig config;
    config.name = name;
    config.templateName = info.name;
    if (!project.Create(folder, config, error)) return false;

    World world;
    SceneCamera camera;
    const fs::path& root = project.Root();
    switch (info.id) {
        case ProjectTemplate::EmptyBaseplate:
            PopulateBaseplateScene(world);
            camera.pitchDeg=-10.f;
            break;
        case ProjectTemplate::AnimeAction:
            WriteStarterAudioFiles(root);
            WriteStarterHudFiles(root);
            WriteFileAtomic(root / "assets/vfx/anime_slash.vfx.json", SerializeVfxSystemToJson(CreateAnimeSlashExplosionPreset()));
            PopulateAnimeScene(world);
            break;
        case ProjectTemplate::PhysicsSandbox:
            PopulatePhysicsScene(world, camera);
            break;
    }
    for (const VfxBuiltinPreset& preset : VfxBuiltinPresets()) { // To change and learn from
        const std::string id = preset.name;
        if (id != "AnimeSlash" && id != "ImpactExplosion") WriteFileAtomic(root / ("assets/vfx/" + id + ".vfx.json"), SerializeVfxSystemToJson(preset.create()));
    }
    WriteFileAtomic(root / ".gitignore", ".autosave/\nexports/\n");
    WriteFileAtomic(root / "AI_CONTEXT.md", kAiContextMarkdown);
    if (!WriteFileAtomic(root / PathFromUtf8(project.config.startupScene), SerializeScene(world, camera))) {
        error = "Could not write the first scene into " + PathToUtf8(root) + ".";
        project.Close();
        return false;
    }
    return true;
}

} // namespace velvet
