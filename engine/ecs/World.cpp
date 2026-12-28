#include "engine/ecs/World.hpp"
#include "engine/ecs/AeroShowcase.hpp"

#include <unordered_map>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Uuid.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

constexpr const char* kDefaultDayCycleScript =
R"LUA(-- Subtle Anime Dusk/Twilight Cycle
local RunService = game:GetService("RunService")
local Lighting = game:GetService("Lighting")

local sunsetSun    = Color3.fromRGB(255, 168, 112)
local twilightSun  = Color3.fromRGB(145, 175, 245)
local sunsetShad   = Color3.fromRGB(78, 56, 108)
local twilightShad = Color3.fromRGB(36, 44, 82)
local sunsetFog    = Color3.fromRGB(92, 76, 128)
local twilightFog  = Color3.fromRGB(26, 32, 62)

local t = 0
RunService.Heartbeat:Connect(function(dt)
    t += dt * 0.18
    local wave = 0.5 + 0.5 * math.sin(t)
    Lighting.SunDirection = Vector3.new(math.cos(t * 0.7), 0.35 + 0.35 * wave, 0.5).Unit
    Lighting.SunColor     = twilightSun:Lerp(sunsetSun, wave)
    Lighting.ShadowColor  = twilightShad:Lerp(sunsetShad, wave)
    Lighting.FogColor     = twilightFog:Lerp(sunsetFog, wave)
end)
)LUA";

constexpr const char* kDefaultHudCombatScript =
R"LUA(-- Phase 5B Interactive Anime Action-RPG HUD + UserInputService Demo!
-- Controls in Play Mode:
--   1 or Left-Click (empty 3D space) : Anime Energy Slash (2s CD)
--   2 or Click [BURST]               : Impact Explosion + Self-Recoil HP Demo (4s CD)
--   3 or Click [HEAL]                : Restore +300 HP (5s CD)
--   Click [MENU]                     : Toggle Tactical Menu (gameProcessed = true!)
--   TAB                              : Toggle MouseBehavior ("LockCenter" vs "Default")
local RunService       = game:GetService("RunService")
local UserInputService = game:GetService("UserInputService")
local StarterGui       = game:GetService("StarterGui")
local VfxService       = game:GetService("VfxService")
local SoundService     = game:GetService("SoundService")
local Lighting         = game:GetService("Lighting")

local hud      = StarterGui:FindFirstChild("MainHud")
local hero     = Workspace:FindFirstChild("AnimeHero")
local slashVfx = hero and hero:FindFirstChild("AnimeSlashVFX")

if not hud or not hero then
    warn("MainHud or AnimeHero not found!")
    return
end

local maxHp, hp = 1000, 1000
local energy = 85
local cd1, cd2, cd3 = 0, 0, 0
local menuOpen = false
local animReturnTimer = 0
local heroYaw = 0

local function RefreshBars()
    local hpPct = math.clamp((hp / maxHp) * 100, 0, 100)
    hud:SetProperty("hp-fill", "width", string.format("%.1f%%", hpPct))
    hud:SetText("hp-text", string.format("%d / %d HP", math.floor(hp), maxHp))
    hud:SetClass("hp-fill", "hp-low", hpPct <= 30)
    hud:SetProperty("energy-fill", "width", string.format("%.1f%%", math.clamp(energy, 0, 100)))
end

local function SetMenuOpen(open)
    menuOpen = open
    hud:SetVisible("menu-panel", menuOpen)
    SoundService:PlayOneShot("assets/audio/ui_click.wav", 0.8, open and 1.15 or 0.9)
    if menuOpen then
        UserInputService.MouseBehavior = "Default"
        hud:SetText("mouse-mode-hint", "MENU OPEN")
    else
        hud:SetText("mouse-mode-hint", "TAB: Lock Camera")
    end
end

local function CastSlash()
    if cd1 > 0 then return end
    cd1 = 1.6
    energy = math.min(100, energy + 14)
    hero:PlayAnimation("Attack", 0.12, 1.15, false)
    animReturnTimer = 0.82
    if slashVfx then
        slashVfx:SetParam("SlashColor", Color3.fromRGB(70, 220, 255))
        slashVfx:SetParam("GlowPower", 4.2)
        slashVfx:Burst(1, "EnergySlashArc")
        slashVfx:Burst(32, "BouncingSparks")
    end
    SoundService:PlayOneShot("assets/audio/anime_slash.wav", 0.95, 1.0, hero.Position)
    RefreshBars()
    print("[Skill 1] Anime Energy Slash!")
end

local function CastBurst()
    if cd2 > 0 then return end
    cd2 = 3.5
    hp = math.max(80, hp - 240) -- Demonstrates live HP drop & red low-HP bar class!
    energy = math.max(0, energy - 35)
    hero:PlayAnimation("Attack", 0.10, 1.30, false)
    animReturnTimer = 0.85

    local impactPos = hero.Position + hero.CFrame.LookVector * 3.0 + Vector3.new(0, 0.4, 0)
    local boom = VfxService:SpawnPreset("ImpactExplosion", CFrame.new(impactPos))
    if boom then
        boom:SetParam("SlashColor", Color3.fromRGB(255, 130, 55))
        boom:SetParam("GlowPower", 5.0)
    end
    SoundService:PlayOneShot("assets/audio/impact_boom.wav", 1.0, 0.95, impactPos)
    RefreshBars()
    print("[Skill 2] Impact Burst! HP now:", hp)
end

local function CastHeal()
    if cd3 > 0 then return end
    cd3 = 4.0
    hp = math.min(maxHp, hp + 350)
    if slashVfx then
        slashVfx:SetParam("SlashColor", Color3.fromRGB(80, 255, 145))
        slashVfx:Burst(1, "ShockwaveRing")
    end
    SoundService:PlayOneShot("assets/audio/ui_click.wav", 1.0, 1.45, hero.Position)
    RefreshBars()
    print("[Skill 3] Healed! HP now:", hp)
end

-- Wire clickable RmlUi HUD buttons & hover feedback
hud:OnClick("skill-1", CastSlash)
hud:OnClick("skill-2", CastBurst)
hud:OnClick("skill-3", CastHeal)

hud:OnClick("menu-btn", function() SetMenuOpen(not menuOpen) end)
hud:OnClick("btn-close-menu", function() SetMenuOpen(false) end)
hud:OnClick("btn-heal", function()
    hp = maxHp
    energy = 100
    RefreshBars()
    SoundService:PlayOneShot("assets/audio/ui_click.wav", 1.0, 1.6)
    print("[Menu] Restored Full HP!")
end)
hud:OnClick("btn-bloom", function()
    Lighting.BloomEnabled = not Lighting.BloomEnabled
    SoundService:PlayOneShot("assets/audio/ui_click.wav", 0.9, 1.2)
    print("[Menu] HDR Bloom =", Lighting.BloomEnabled)
end)

hud:OnHover("menu-btn", function(hovered)
    hud:SetClass("menu-btn", "hovered", hovered)
end)

-- UserInputService keyboard & mouse gameplay controls
UserInputService.InputBegan:Connect(function(input, gameProcessed)
    if gameProcessed then
        -- RmlUi button/panel consumed this click â€” don't attack!
        return
    end

    if input.UserInputType == Enum.UserInputType.Keyboard then
        if input.KeyCode == Enum.KeyCode.One then CastSlash()
        elseif input.KeyCode == Enum.KeyCode.Two then CastBurst()
        elseif input.KeyCode == Enum.KeyCode.Three then CastHeal()
        elseif input.KeyCode == Enum.KeyCode.Tab and not menuOpen then
            if UserInputService.MouseBehavior == "Default" then
                UserInputService.MouseBehavior = "LockCenter"
                hud:SetText("mouse-mode-hint", "LOCKED (ESC/TAB unlock)")
            else
                UserInputService.MouseBehavior = "Default"
                hud:SetText("mouse-mode-hint", "TAB: Lock Camera")
            end
        end
    elseif input.UserInputType == Enum.UserInputType.MouseButton1 and not menuOpen then
        CastSlash()
    end
end)

UserInputService.MouseMoved:Connect(function(dx, dy)
    if UserInputService.MouseBehavior == "LockCenter" then
        heroYaw -= dx * 0.008
        hero.CFrame = CFrame.new(hero.Position) * CFrame.Angles(0, heroYaw, 0)
    end
end)

hero:PlayAnimation("Idle", 0.2, 1.0, true)
RefreshBars()
print("=== Phase 5B RmlUi HUD + UserInputService Ready! Press 1/2/3, Click Skills, or Click MENU ===")

-- Live cooldown & subtle energy regen loop
RunService.Heartbeat:Connect(function(dt)
    local function tickCd(val, slotId, textId)
        if val > 0 then
            val = math.max(0, val - dt)
            hud:SetClass(slotId, "on-cooldown", val > 0)
            hud:SetText(textId, val > 0 and string.format("%.1fs", val) or "READY")
        end
        return val
    end

    cd1 = tickCd(cd1, "skill-1", "cd-1")
    cd2 = tickCd(cd2, "skill-2", "cd-2")
    cd3 = tickCd(cd3, "skill-3", "cd-3")

    if animReturnTimer > 0 then
        animReturnTimer -= dt
        if animReturnTimer <= 0 then
            hero:PlayAnimation("Idle", 0.25, 1.0, true)
        end
    end

    -- Smooth WASD hero movement (relative to the camera) when not holding right-mouse fly camera!
    if not menuOpen and not UserInputService:IsMouseButtonDown("MouseButton2") then
        local mx = (UserInputService:IsKeyDown("D") and 1 or 0) - (UserInputService:IsKeyDown("A") and 1 or 0)
        local mz = (UserInputService:IsKeyDown("S") and 1 or 0) - (UserInputService:IsKeyDown("W") and 1 or 0)
        if mx ~= 0 or mz ~= 0 then
            local look = workspace.CurrentCamera.CFrame.LookVector
            local forward = Vector3.new(look.X, 0, look.Z).Unit
            local right = forward:Cross(Vector3.yAxis)
            local move = (right * mx - forward * mz).Unit * (6.5 * dt)
            hero.Position = hero.Position + move
        end
    end
end)
)LUA";

constexpr const char* kDefaultShockwaveSlamScript =
R"LUA(-- Phase 8B Demo: Press [E] for Anime Shockwave Slam!
-- Uses TweenService, Debris, CollectionService, Workspace:GetPartBoundsInRadius, task.wait & VfxService.
local UserInputService  = game:GetService("UserInputService")
local TweenService      = game:GetService("TweenService")
local Debris            = game:GetService("Debris")
local CollectionService = game:GetService("CollectionService")
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local VfxService        = game:GetService("VfxService")
local SoundService      = game:GetService("SoundService")
local Lighting          = game:GetService("Lighting")

local hero = workspace:FindFirstChild("AnimeHero")
local ringTemplate = ReplicatedStorage:FindFirstChild("ShockwaveRingTemplate")
local SLAM_RADIUS = 14.0
local lastSlam = -10.0

local function SpawnRing(origin, startColor, endColor, maxDiameter, duration, delaySec)
    local ring = ringTemplate and ringTemplate:Clone() or Instance.new("Part")
    ring.Name = "ShockwaveRing"
    ring.Anchored = true
    ring.CanCollide = false
    ring.Color = startColor
    ring.Transparency = 0.15
    ring.Size = Vector3.new(1.5, 0.28, 1.5)
    ring.CFrame = CFrame.new(origin + Vector3.new(0, 0.25, 0))
    ring.Parent = workspace

    local tw = TweenService:Create(
        ring,
        TweenInfo.new(duration, Enum.EasingStyle.Exponential, Enum.EasingDirection.Out, 0, false, delaySec),
        {
            Size = Vector3.new(maxDiameter, 0.08, maxDiameter),
            Transparency = 1.0,
            Color = endColor,
            CFrame = CFrame.new(origin + Vector3.new(0, 0.65, 0)) * CFrame.Angles(0, math.rad(135), 0),
        }
    )
    tw:Play()
    Debris:AddItem(ring, duration + delaySec + 0.1)
end

local function TriggerShockwaveSlam()
    local now = os.clock()
    if now - lastSlam < 1.0 then return end
    lastSlam = now

    local origin = hero and hero.Position or Vector3.new(0, 0.5, 0)
    if hero then hero:PlayAnimation("Attack", 0.08, 1.35, false) end
    task.wait(0.10)

    SpawnRing(origin, Color3.fromHex("#38e8ff"), Color3.fromHex("#7c4dff"), SLAM_RADIUS * 1.9, 0.55, 0.0)
    SpawnRing(origin, Color3.fromHex("#ff4fd8"), Color3.fromHex("#ffe066"), SLAM_RADIUS * 1.3, 0.45, 0.06)

    TweenService:Create(
        Lighting,
        TweenInfo.new(0.18, Enum.EasingStyle.Quad, Enum.EasingDirection.Out, 0, true),
        { BloomIntensity = 1.45 }
    ):Play()

    local boom = VfxService:SpawnPreset("ImpactExplosion", CFrame.new(origin + Vector3.new(0, 0.5, 0)))
    if boom then
        boom:SetParam("SlashColor", Color3.fromRGB(80, 225, 255))
        boom:SetParam("GlowPower", 5.0)
        Debris:AddItem(boom, 2.5)
    end
    SoundService:PlayOneShot("assets/audio/impact_boom.wav", 1.0, 0.92, origin)

    local overlap = OverlapParams.new()
    overlap.FilterType = Enum.RaycastFilterType.Exclude
    local ignore = {}
    if hero then table.insert(ignore, hero) end
    local bp = workspace:FindFirstChild("Baseplate")
    if bp then table.insert(ignore, bp) end
    overlap.FilterDescendantsInstances = ignore

    local hits = workspace:GetPartBoundsInRadius(origin, SLAM_RADIUS, overlap)
    local launched = 0
    for _, part in hits do
        if CollectionService:HasTag(part, "Enemy") then
            launched += 1
            TweenService:Create(
                part,
                TweenInfo.new(0.22, Enum.EasingStyle.Sine, Enum.EasingDirection.Out, 0, true),
                { Color = Color3.fromRGB(255, 255, 255) }
            ):Play()
            local delta = part.Position - origin
            local horiz = Vector3.new(delta.X, 0, delta.Z)
            local dir = (horiz.Magnitude > 0.01) and horiz.Unit or Vector3.xAxis
            local volume = part.Size.X * part.Size.Y * part.Size.Z
            part:ApplyImpulse((dir * 14.0 + Vector3.new(0, 18.0, 0)) * (volume * 1000.0))
        end
    end
    print(string.format("[ShockwaveSlam] Launched %d tagged Enemy part(s)!", launched))
end

UserInputService.InputBegan:Connect(function(input, gameProcessed)
    if gameProcessed then return end
    if input.UserInputType == Enum.UserInputType.Keyboard and input.KeyCode == Enum.KeyCode.E then
        TriggerShockwaveSlam()
    end
end)
print("[ShockwaveSlam] Press [E] to unleash Anime Shockwave Slam!")
)LUA";

} // namespace

World::World() {
    ResetEmpty();
}

void World::ResetEmpty() {
    m_registry.clear();
    m_byUuid.clear();
    uint64_t serviceUuid = 1;

    auto makeService = [&](const char* name, ClassType type) {
        entt::entity e = m_registry.create();
        m_registry.emplace<InstanceComponent>(e, InstanceComponent{name, type});
        m_registry.emplace<HierarchyComponent>(e);
        AssignUuid(e, serviceUuid++);
        m_registry.emplace<TransformComponent>(e, TransformComponent{
            glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::mat4(1.0f)
        });
        return e;
    };

    m_dataModel         = makeService("game",              ClassType::DataModel);
    m_workspace         = makeService("Workspace",         ClassType::Workspace);
    m_lighting          = makeService("Lighting",          ClassType::Lighting);
    m_soundService      = makeService("SoundService",      ClassType::SoundService);
    m_starterGui        = makeService("StarterGui",        ClassType::StarterGui);
    m_replicatedStorage = makeService("ReplicatedStorage", ClassType::ReplicatedStorage);
    m_serverStorage     = makeService("ServerStorage",     ClassType::ServerStorage);

    m_registry.emplace<LightingComponent>(m_lighting);
    m_registry.emplace<SoundServiceComponent>(m_soundService);

    AppendChild(m_dataModel, m_workspace);
    AppendChild(m_dataModel, m_lighting);
    AppendChild(m_dataModel, m_soundService);
    AppendChild(m_dataModel, m_starterGui);
    AppendChild(m_dataModel, m_replicatedStorage);
    AppendChild(m_dataModel, m_serverStorage);
}

void World::AssignUuid(entt::entity entity, uint64_t uuid) {
    m_registry.emplace_or_replace<UuidComponent>(entity, UuidComponent{uuid});
    m_byUuid[uuid] = entity;
}

uint64_t World::GetUuid(entt::entity entity) const {
    const auto* c = IsValid(entity) ? m_registry.try_get<UuidComponent>(entity) : nullptr;
    return c ? c->value : 0;
}

entt::entity World::FindByUuid(uint64_t uuid) const {
    const auto it = m_byUuid.find(uuid);
    return it != m_byUuid.end() ? it->second : entt::null;
}

bool World::SetUuid(entt::entity entity, uint64_t uuid) {
    if (!IsValid(entity) || IsProtectedService(entity) || uuid < kFirstRandomUuid) return false;
    const entt::entity owner = FindByUuid(uuid);
    if (owner != entt::null) return owner == entity;
    m_byUuid.erase(GetUuid(entity));
    AssignUuid(entity, uuid);
    return true;
}

const LightingComponent& World::GetLightingSettings() const {
    static const LightingComponent kFallback{};
    if (IsValid(m_lighting)) {
        if (const auto* lc = m_registry.try_get<LightingComponent>(m_lighting)) return *lc;
    }
    return kFallback;
}

const SoundServiceComponent& World::GetSoundServiceSettings() const {
    static const SoundServiceComponent kFallback{};
    if (IsValid(m_soundService)) {
        if (const auto* ss = m_registry.try_get<SoundServiceComponent>(m_soundService)) return *ss;
    }
    return kFallback;
}

void World::PopulateDefaultScene() {
    ResetEmpty();


    // Phase 5B Starter ScreenGui HUD under game.StarterGui
    entt::entity mainHud = CreateInstance(ClassType::ScreenGui, "MainHud", m_starterGui);
    {
        auto& sg = m_registry.get<ScreenGuiComponent>(mainHud);
        sg.documentPath = "assets/ui/hud.rml";
        sg.enabled      = true;
        sg.zIndex       = 0;
    }

    // Baseplate
    entt::entity baseplate = CreateInstance(ClassType::Part, "Baseplate", m_workspace);
    {
        auto& tr = m_registry.get<TransformComponent>(baseplate);
        tr.position = glm::vec3(0.0f, -0.5f, 0.0f);
        tr.size = glm::vec3(56.0f, 1.0f, 56.0f);
        m_registry.get<PartComponent>(baseplate).color = Rgb(0x78bd38);
        m_registry.get<PartComponent>(baseplate).locked = true;
        m_registry.get<PartComponent>(baseplate).receiveCaustics = false;
    m_registry.get<PartComponent>(baseplate).surfaceType = "Grass";
    m_registry.get<PartComponent>(baseplate).macroVariation = .85f;
    m_registry.get<PartComponent>(baseplate).glossiness = .18f;
        m_registry.get<PartComponent>(baseplate).reflectivity = .035f;
        m_registry.get<PartComponent>(baseplate).fresnelStrength = .05f;
        m_registry.get<PartComponent>(baseplate).specularStrength = .07f;
        auto& phys = m_registry.get<PhysicsBodyComponent>(baseplate);
        phys.anchored = true;
        phys.friction = 0.6f;
        phys.restitution = 0.2f;
    }

    // Skinned AnimeHero
    entt::entity hero = CreateInstance(ClassType::MeshPart, "AnimeHero", m_workspace);
    {
        auto& tr = m_registry.get<TransformComponent>(hero);
        tr.position = glm::vec3(0.0f, 0.0f, 0.0f);
        tr.size = glm::vec3(1.35f, 1.35f, 1.35f);
        m_registry.get<PartComponent>(hero).color = glm::vec3(0.92f, 0.94f, 1.00f);
        m_registry.get<MeshPartComponent>(hero).meshPath = "__procedural_hero__";
        auto& anim = m_registry.get<AnimatorComponent>(hero);
        anim.currentClip = "Idle";
        anim.speed = 1.0f;
        anim.looped = true;
        anim.playing = true;
        m_registry.get<PhysicsBodyComponent>(hero).anchored = true;
    }

    // Niagara VFX attached to WeaponTip
    entt::entity slashVfx = CreateInstance(ClassType::VfxSystem, "AnimeSlashVFX", hero);
    {
        auto& vfx = m_registry.get<VfxSystemComponent>(slashVfx);
        vfx = CreateAnimeSlashExplosionPreset();
        vfx.attachBone = "WeaponTip";
    }

    // 3D Spatialized Looping Aura Sound under AnimeHero
    entt::entity auraSound = CreateInstance(ClassType::Sound, "AuraHumSound", hero);
    {
        auto& snd = m_registry.get<SoundComponent>(auraSound);
        snd.audioPath   = "assets/audio/aura_hum.wav";
        snd.volume      = 0.38f;
        snd.pitch       = 1.0f;
        snd.looped      = true;
        snd.playOnStart = true;
        snd.spatial3D   = true;
        snd.minDistance = 2.0f;
        snd.maxDistance = 30.0f;
        snd.group       = "BGM";
    }

    // Arena Pillars
    entt::entity pillarL = CreateInstance(ClassType::Part, "ArenaPillarL", m_workspace);
    {
        auto& tr = m_registry.get<TransformComponent>(pillarL);
        tr.position = glm::vec3(-5.0f, 3.0f, 2.5f);
        tr.size = glm::vec3(1.6f, 6.0f, 1.6f);
        m_registry.get<PartComponent>(pillarL).color = glm::vec3(0.76f, 0.74f, 0.82f);
        m_registry.get<PhysicsBodyComponent>(pillarL).anchored = true;
    }

    entt::entity pillarR = CreateInstance(ClassType::Part, "ArenaPillarR", m_workspace);
    {
        auto& tr = m_registry.get<TransformComponent>(pillarR);
        tr.position = glm::vec3(5.0f, 3.0f, 2.5f);
        tr.size = glm::vec3(1.6f, 6.0f, 1.6f);
        m_registry.get<PartComponent>(pillarR).color = glm::vec3(0.76f, 0.74f, 0.82f);
        m_registry.get<PhysicsBodyComponent>(pillarR).anchored = true;
    }

    // Tagged "Enemy" target dummies around the arena for Phase 8B Shockwave Slam!
    const glm::vec3 enemyPositions[] = {
        {-3.5f, 1.0f, -4.5f},
        { 0.0f, 1.0f, -6.0f},
        { 3.5f, 1.0f, -4.5f},
        {-4.2f, 1.0f, -1.0f},
        { 4.2f, 1.0f, -1.0f},
    };
    for (int i = 0; i < 5; ++i) {
        entt::entity enemy = CreateInstance(ClassType::Part, "EnemyDummy" + std::to_string(i + 1), m_workspace);
        auto& tr = m_registry.get<TransformComponent>(enemy);
        tr.position = enemyPositions[i];
        tr.size = glm::vec3(1.2f, 2.0f, 1.2f);
        m_registry.get<PartComponent>(enemy).color = glm::vec3(0.92f, 0.24f, 0.42f);
        auto& phys = m_registry.get<PhysicsBodyComponent>(enemy);
        phys.anchored = false;
        phys.friction = 0.5f;
        phys.restitution = 0.25f;
        m_registry.emplace<TagsComponent>(enemy, TagsComponent{{"Enemy"}});
    }

    // ReplicatedStorage template prefab for Shockwave Slam rings
    entt::entity ringTemplate = CreateInstance(ClassType::Part, "ShockwaveRingTemplate", m_replicatedStorage);
    {
        auto& tr = m_registry.get<TransformComponent>(ringTemplate);
        tr.size = glm::vec3(1.5f, 0.28f, 1.5f);
        auto& pc = m_registry.get<PartComponent>(ringTemplate);
        pc.color = glm::vec3(0.22f, 0.91f, 1.0f);
        pc.transparency = 0.15f;
        auto& phys = m_registry.get<PhysicsBodyComponent>(ringTemplate);
        phys.anchored = true;
        phys.canCollide = false;
    }

    // Scripts
    entt::entity hudScript = CreateInstance(ClassType::Script, "HudCombatScript", m_workspace);
    m_registry.get<ScriptComponent>(hudScript).source = kDefaultHudCombatScript;

    entt::entity dayScript = CreateInstance(ClassType::Script, "DayCycleScript", m_workspace);
    m_registry.get<ScriptComponent>(dayScript).source = kDefaultDayCycleScript;
    m_registry.get<ScriptComponent>(dayScript).enabled = false;
    ToggleAero(*this);

    entt::entity slamScript = CreateInstance(ClassType::Script, "ShockwaveSlamScript", m_workspace);
    m_registry.get<ScriptComponent>(slamScript).source = kDefaultShockwaveSlamScript;

    UpdateTransforms();
}

entt::entity World::CreateInstance(ClassType type, const std::string& name, entt::entity parent) {
    entt::entity e = m_registry.create();
    m_registry.emplace<InstanceComponent>(e, InstanceComponent{name, type});
    m_registry.emplace<HierarchyComponent>(e);
    AssignUuid(e, GenerateUuid());

    TransformComponent tr;
    if (type == ClassType::Part) {
        tr.size = glm::vec3(4.0f, 1.0f, 2.0f);
        m_registry.emplace<PartComponent>(e);
        m_registry.emplace<PhysicsBodyComponent>(e);
    } else if (type == ClassType::MeshPart) {
        tr.size = glm::vec3(1.0f, 1.0f, 1.0f);
        m_registry.emplace<PartComponent>(e, PartComponent{glm::vec3(1.0f, 1.0f, 1.0f)});
        m_registry.emplace<MeshPartComponent>(e);
        m_registry.emplace<AnimatorComponent>(e);
        m_registry.emplace<PhysicsBodyComponent>(e);
    } else if (type == ClassType::PointLight || type == ClassType::SpotLight || type == ClassType::AreaLight || type == ClassType::EmissiveLight) {
        tr.size = glm::vec3(1.f);
        m_registry.emplace<LightComponent>(e);
    } else if (type == ClassType::Terrain) {
        tr.size = glm::vec3(1.0f);
        tr.position.y = -20.0f; // Room to dig below y = 0
        m_registry.emplace<TerrainComponent>(e).grid = FlatTerrainGrid();
    } else if (type == ClassType::VfxSystem) {
        tr.size = glm::vec3(1.0f, 1.0f, 1.0f);
        m_registry.emplace<VfxSystemComponent>(e, CreateAnimeSlashExplosionPreset());
    } else if (type == ClassType::Sound) {
        tr.size = glm::vec3(1.0f, 1.0f, 1.0f);
        m_registry.emplace<SoundComponent>(e);
    } else if (type == ClassType::ScreenGui) {
        tr.size = glm::vec3(1.0f, 1.0f, 1.0f);
        m_registry.emplace<ScreenGuiComponent>(e);
    } else {
        tr.size = glm::vec3(1.0f, 1.0f, 1.0f);
    }

    if (type == ClassType::Script) {
        ScriptComponent sc;
        sc.source = "-- New Luau Script\nprint(\"Hello from \" .. script.Name)\n";
        m_registry.emplace<ScriptComponent>(e, std::move(sc));
    } else if (type == ClassType::ModuleScript) {
        ScriptComponent sc;
        sc.source = "-- New Luau ModuleScript\nlocal module = {}\n\nreturn module\n";
        m_registry.emplace<ScriptComponent>(e, std::move(sc));
    }

    m_registry.emplace<TransformComponent>(e, tr);
    m_registry.emplace<DirtyTransformTag>(e);

    if (parent != entt::null && IsValid(parent)) {
        AppendChild(parent, e);
    }
    return e;
}

entt::entity World::CreateInstanceByClassName(std::string_view className, entt::entity parent) {
    if (className == "PointLight") return CreateInstance(ClassType::PointLight, std::string(className), parent);
    if (className == "AreaLight") return CreateInstance(ClassType::AreaLight, std::string(className), parent);
    if (className == "EmissiveLight") return CreateInstance(ClassType::EmissiveLight, std::string(className), parent);
    if (className == "SpotLight") return CreateInstance(ClassType::SpotLight, std::string(className), parent);
    if (className == "Part")      return CreateInstance(ClassType::Part, "Part", parent);
    if (className == "MeshPart")  return CreateInstance(ClassType::MeshPart, "MeshPart", parent);
    if (className == "VfxSystem") return CreateInstance(ClassType::VfxSystem, "VfxSystem", parent);
    if (className == "Sound")     return CreateInstance(ClassType::Sound, "Sound", parent);
    if (className == "ScreenGui") return CreateInstance(ClassType::ScreenGui, "ScreenGui", parent);
    if (className == "Script")       return CreateInstance(ClassType::Script, "Script", parent);
    if (className == "ModuleScript") return CreateInstance(ClassType::ModuleScript, "ModuleScript", parent);
    if (className == "Folder")       return CreateInstance(ClassType::Folder, "Folder", parent);
    if (className == "Terrain")      return CreateInstance(ClassType::Terrain, "Terrain", parent);
    return entt::null;
}

void World::UnlinkFromParent(entt::entity child) {
    auto& hc = m_registry.get<HierarchyComponent>(child);
    if (hc.parent == entt::null || !IsValid(hc.parent)) {
        hc.parent = entt::null; hc.prevSibling = entt::null; hc.nextSibling = entt::null;
        return;
    }

    auto& hp = m_registry.get<HierarchyComponent>(hc.parent);
    if (hc.prevSibling != entt::null) m_registry.get<HierarchyComponent>(hc.prevSibling).nextSibling = hc.nextSibling;
    else hp.firstChild = hc.nextSibling;
    if (hc.nextSibling != entt::null) m_registry.get<HierarchyComponent>(hc.nextSibling).prevSibling = hc.prevSibling;
    if (hp.childCount > 0) --hp.childCount;

    hc.parent = entt::null; hc.prevSibling = entt::null; hc.nextSibling = entt::null;
}

void World::AppendChild(entt::entity parent, entt::entity child) {
    auto& hp = m_registry.get<HierarchyComponent>(parent);
    auto& hc = m_registry.get<HierarchyComponent>(child);
    hc.parent = parent; hc.prevSibling = entt::null; hc.nextSibling = entt::null;

    if (hp.firstChild == entt::null) {
        hp.firstChild = child;
    } else {
        entt::entity tail = hp.firstChild;
        while (true) {
            auto& ht = m_registry.get<HierarchyComponent>(tail);
            if (ht.nextSibling == entt::null) { ht.nextSibling = child; hc.prevSibling = tail; break; }
            tail = ht.nextSibling;
        }
    }
    ++hp.childCount;
}

bool World::IsDescendantOf(entt::entity entity, entt::entity potentialAncestor) const {
    if (!IsValid(entity) || !IsValid(potentialAncestor)) return false;
    entt::entity curr = entity;
    while (curr != entt::null && IsValid(curr)) {
        if (curr == potentialAncestor) return true;
        curr = m_registry.get<HierarchyComponent>(curr).parent;
    }
    return false;
}

bool World::SetParent(entt::entity child, entt::entity newParent, bool keepWorldTransform) {
    if (!IsValid(child) || IsProtectedService(child)) return false;
    if (newParent != entt::null) {
        if (!IsValid(newParent) || child == newParent || IsDescendantOf(newParent, child)) return false;
    }

    auto& hc = m_registry.get<HierarchyComponent>(child);
    if (hc.parent == newParent) return true;

    glm::mat4 oldWorld(1.0f);
    if (keepWorldTransform) oldWorld = GetWorldMatrix(child);

    UnlinkFromParent(child);
    if (newParent != entt::null) AppendChild(newParent, child);

    if (keepWorldTransform) {
        SetWorldTransform(child, glm::vec3(oldWorld[3]), glm::normalize(glm::quat_cast(glm::mat3(oldWorld))));
    } else {
        MarkTransformDirty(child);
    }
    return true;
}

void World::MoveBefore(entt::entity child, entt::entity sibling) {
    if (!IsValid(child) || child == sibling) return;
    auto& hc = m_registry.get<HierarchyComponent>(child);
    if (sibling == entt::null) {
        const entt::entity owner = hc.parent;
        if (owner == entt::null || hc.nextSibling == entt::null) return;
        UnlinkFromParent(child);
        AppendChild(owner, child);
        return;
    }
    if (!IsValid(sibling)) return;
    auto& hs = m_registry.get<HierarchyComponent>(sibling);
    const entt::entity parent = hc.parent;
    if (parent == entt::null || hs.parent != parent || hc.nextSibling == sibling) return;

    UnlinkFromParent(child);
    auto& hp = m_registry.get<HierarchyComponent>(parent);
    hc.parent = parent;
    hc.prevSibling = hs.prevSibling;
    hc.nextSibling = sibling;
    if (hs.prevSibling != entt::null) m_registry.get<HierarchyComponent>(hs.prevSibling).nextSibling = child;
    else hp.firstChild = child;
    hs.prevSibling = child;
    ++hp.childCount;
}

void World::DestroyRecursive(entt::entity entity) {
    for (entt::entity c : GetChildren(entity)) DestroyRecursive(c);
    m_byUuid.erase(GetUuid(entity));
    m_registry.destroy(entity);
}

void World::DestroyEntity(entt::entity entity) {
    if (!IsValid(entity) || IsProtectedService(entity)) return;
    UnlinkFromParent(entity);
    DestroyRecursive(entity);
}

entt::entity World::CloneEntity(entt::entity source, entt::entity newParent) {
    if (!IsValid(source) || IsProtectedService(source)) return entt::null;

    const auto& srcInst = m_registry.get<InstanceComponent>(source);
    entt::entity dst = m_registry.create();
    m_registry.emplace<InstanceComponent>(dst, srcInst);
    m_registry.emplace<HierarchyComponent>(dst);
    AssignUuid(dst, GenerateUuid());

    if (auto* tr = m_registry.try_get<TransformComponent>(source)) {
        m_registry.emplace<TransformComponent>(dst, *tr);
        m_registry.emplace<DirtyTransformTag>(dst);
    }
    if (auto* x = m_registry.try_get<LightComponent>(source)) m_registry.emplace<LightComponent>(dst, *x);
    if (auto* x = m_registry.try_get<TerrainComponent>(source)) m_registry.emplace<TerrainComponent>(dst, *x);
    if (auto* part = m_registry.try_get<PartComponent>(source))        m_registry.emplace<PartComponent>(dst, *part);
    if (auto* mp   = m_registry.try_get<MeshPartComponent>(source))    m_registry.emplace<MeshPartComponent>(dst, *mp);
    if (auto* anim = m_registry.try_get<AnimatorComponent>(source))    m_registry.emplace<AnimatorComponent>(dst, *anim);
    if (auto* vfx  = m_registry.try_get<VfxSystemComponent>(source))   m_registry.emplace<VfxSystemComponent>(dst, *vfx);
    if (auto* snd  = m_registry.try_get<SoundComponent>(source))       m_registry.emplace<SoundComponent>(dst, *snd);
    if (auto* sg   = m_registry.try_get<ScreenGuiComponent>(source))   m_registry.emplace<ScreenGuiComponent>(dst, *sg);
    if (auto* phys = m_registry.try_get<PhysicsBodyComponent>(source)) m_registry.emplace<PhysicsBodyComponent>(dst, *phys);
    if (auto* sc   = m_registry.try_get<ScriptComponent>(source))      m_registry.emplace<ScriptComponent>(dst, *sc);
    if (auto* attr = m_registry.try_get<AttributesComponent>(source))  m_registry.emplace<AttributesComponent>(dst, *attr);
    if (auto* tags = m_registry.try_get<TagsComponent>(source))        m_registry.emplace<TagsComponent>(dst, *tags);

    if (newParent != entt::null && IsValid(newParent)) AppendChild(newParent, dst);
    for (entt::entity child : GetChildren(source)) CloneEntity(child, dst);
    return dst;
}

entt::entity World::FindFirstChild(entt::entity parent, std::string_view name, bool recursive) const {
    if (!IsValid(parent)) return entt::null;
    const auto& hp = m_registry.get<HierarchyComponent>(parent);
    for (entt::entity c = hp.firstChild; c != entt::null; c = m_registry.get<HierarchyComponent>(c).nextSibling) {
        if (m_registry.get<InstanceComponent>(c).name == name) return c;
        if (recursive) {
            entt::entity found = FindFirstChild(c, name, true);
            if (found != entt::null) return found;
        }
    }
    return entt::null;
}

entt::entity World::FindFirstChildOfClass(entt::entity parent, std::string_view className) const {
    if (!IsValid(parent)) return entt::null;
    const auto& hp = m_registry.get<HierarchyComponent>(parent);
    for (entt::entity c = hp.firstChild; c != entt::null; c = m_registry.get<HierarchyComponent>(c).nextSibling) {
        if (ClassTypeToString(m_registry.get<InstanceComponent>(c).classType) == className) return c;
    }
    return entt::null;
}

entt::entity World::FindFirstChildWhichIsA(entt::entity parent, std::string_view className, bool recursive) const {
    if (!IsValid(parent)) return entt::null;
    const auto& hp = m_registry.get<HierarchyComponent>(parent);
    for (entt::entity c = hp.firstChild; c != entt::null; c = m_registry.get<HierarchyComponent>(c).nextSibling) {
        if (IsClassA(m_registry.get<InstanceComponent>(c).classType, className)) return c;
        if (recursive) {
            entt::entity found = FindFirstChildWhichIsA(c, className, true);
            if (found != entt::null) return found;
        }
    }
    return entt::null;
}

std::vector<entt::entity> World::GetChildren(entt::entity parent) const {
    std::vector<entt::entity> out;
    if (!IsValid(parent)) return out;
    const auto& hp = m_registry.get<HierarchyComponent>(parent);
    out.reserve(hp.childCount);
    for (entt::entity c = hp.firstChild; c != entt::null; c = m_registry.get<HierarchyComponent>(c).nextSibling) {
        out.push_back(c);
    }
    return out;
}

std::vector<entt::entity> World::GetDescendants(entt::entity parent) const {
    std::vector<entt::entity> out;
    if (!IsValid(parent)) return out;
    auto collect = [&](auto&& self, entt::entity node) -> void {
        const auto& hp = m_registry.get<HierarchyComponent>(node);
        for (entt::entity c = hp.firstChild; c != entt::null; c = m_registry.get<HierarchyComponent>(c).nextSibling) {
            out.push_back(c);
            self(self, c);
        }
    };
    collect(collect, parent);
    return out;
}

std::string World::GetFullName(entt::entity entity) const {
    if (!IsValid(entity)) return "";
    std::vector<std::string> parts;
    for (entt::entity curr = entity; curr != entt::null && IsValid(curr);
         curr = m_registry.get<HierarchyComponent>(curr).parent) {
        if (curr == m_dataModel && !parts.empty()) break;
        parts.push_back(m_registry.get<InstanceComponent>(curr).name);
    }
    std::string out;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        if (!out.empty()) out += '.';
        out += *it;
    }
    return out;
}

void World::MarkTransformDirty(entt::entity entity) {
    if (!IsValid(entity)) return;
    if (!m_registry.all_of<DirtyTransformTag>(entity)) m_registry.emplace<DirtyTransformTag>(entity);
    const auto& hc = m_registry.get<HierarchyComponent>(entity);
    for (entt::entity c = hc.firstChild; c != entt::null; c = m_registry.get<HierarchyComponent>(c).nextSibling) {
        MarkTransformDirty(c);
    }
}

void World::UpdateSubtreeTransforms(entt::entity entity, const glm::mat4& parentWorld, bool parentDirty) {
    bool dirty = parentDirty || m_registry.all_of<DirtyTransformTag>(entity);
    auto& tr = m_registry.get<TransformComponent>(entity);
    if (dirty) {
        glm::mat4 local = glm::translate(glm::mat4(1.0f), tr.position) * glm::mat4_cast(tr.rotation);
        tr.worldMatrix = parentWorld * local;
        m_registry.remove<DirtyTransformTag>(entity);
    }
    const auto& hc = m_registry.get<HierarchyComponent>(entity);
    for (entt::entity c = hc.firstChild; c != entt::null; c = m_registry.get<HierarchyComponent>(c).nextSibling) {
        UpdateSubtreeTransforms(c, tr.worldMatrix, dirty);
    }
}

void World::UpdateTransforms() {
    if (IsValid(m_dataModel)) UpdateSubtreeTransforms(m_dataModel, glm::mat4(1.0f), false);
}

glm::mat4 World::GetWorldMatrix(entt::entity entity) {
    if (!IsValid(entity)) return glm::mat4(1.0f);
    std::vector<entt::entity> chain;
    for (entt::entity curr = entity; curr != entt::null && IsValid(curr);
         curr = m_registry.get<HierarchyComponent>(curr).parent) {
        chain.push_back(curr);
    }
    bool anyDirty = false;
    glm::mat4 parentWorld(1.0f);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        entt::entity e = *it;
        auto& tr = m_registry.get<TransformComponent>(e);
        if (anyDirty || m_registry.all_of<DirtyTransformTag>(e)) {
            anyDirty = true;
            glm::mat4 local = glm::translate(glm::mat4(1.0f), tr.position) * glm::mat4_cast(tr.rotation);
            tr.worldMatrix = parentWorld * local;
            m_registry.remove<DirtyTransformTag>(e);
        }
        parentWorld = tr.worldMatrix;
    }
    return m_registry.get<TransformComponent>(entity).worldMatrix;
}

void World::SetWorldTransform(entt::entity entity, const glm::vec3& worldPos, const glm::quat& worldRot) {
    if (!IsValid(entity)) return;
    entt::entity parent = m_registry.get<HierarchyComponent>(entity).parent;
    glm::mat4 parentWorld = (parent != entt::null && IsValid(parent)) ? GetWorldMatrix(parent) : glm::mat4(1.0f);

    glm::mat4 desiredWorld = glm::translate(glm::mat4(1.0f), worldPos) * glm::mat4_cast(glm::normalize(worldRot));
    glm::mat4 local = glm::inverse(parentWorld) * desiredWorld;

    auto& tr = m_registry.get<TransformComponent>(entity);
    tr.position = glm::vec3(local[3]);
    tr.rotation = glm::normalize(glm::quat_cast(glm::mat3(local)));
    tr.worldMatrix = desiredWorld;
    MarkTransformDirty(entity);
}

void World::CloneTo(World& dst) const {
    dst.m_registry.clear();
    dst.m_byUuid.clear();
    std::unordered_map<entt::entity, entt::entity> remap;

    auto view = m_registry.view<InstanceComponent>();
    remap.reserve(view.size());
    for (entt::entity srcEnt : view) remap[srcEnt] = dst.m_registry.create();

    auto mapEnt = [&](entt::entity e) -> entt::entity {
        if (e == entt::null) return entt::null;
        auto it = remap.find(e);
        return (it != remap.end()) ? it->second : entt::null;
    };

    for (entt::entity srcEnt : view) {
        entt::entity dstEnt = remap[srcEnt];
        dst.m_registry.emplace<InstanceComponent>(dstEnt, m_registry.get<InstanceComponent>(srcEnt));
        dst.AssignUuid(dstEnt, GetUuid(srcEnt));

        const auto& srcH = m_registry.get<HierarchyComponent>(srcEnt);
        HierarchyComponent dstH;
        dstH.parent      = mapEnt(srcH.parent);
        dstH.firstChild  = mapEnt(srcH.firstChild);
        dstH.prevSibling = mapEnt(srcH.prevSibling);
        dstH.nextSibling = mapEnt(srcH.nextSibling);
        dstH.childCount  = srcH.childCount;
        dst.m_registry.emplace<HierarchyComponent>(dstEnt, dstH);

        if (const auto* tr   = m_registry.try_get<TransformComponent>(srcEnt)) {
            dst.m_registry.emplace<TransformComponent>(dstEnt, *tr);
            dst.m_registry.emplace<DirtyTransformTag>(dstEnt);
        }
        if (auto* x = m_registry.try_get<LightComponent>(srcEnt)) dst.m_registry.emplace<LightComponent>(dstEnt, *x);
        if (auto* x = m_registry.try_get<TerrainComponent>(srcEnt)) dst.m_registry.emplace<TerrainComponent>(dstEnt, *x);
        if (const auto* part = m_registry.try_get<PartComponent>(srcEnt))        dst.m_registry.emplace<PartComponent>(dstEnt, *part);
        if (const auto* mp   = m_registry.try_get<MeshPartComponent>(srcEnt))    dst.m_registry.emplace<MeshPartComponent>(dstEnt, *mp);
        if (const auto* anim = m_registry.try_get<AnimatorComponent>(srcEnt))    dst.m_registry.emplace<AnimatorComponent>(dstEnt, *anim);
        if (const auto* vfx  = m_registry.try_get<VfxSystemComponent>(srcEnt))   dst.m_registry.emplace<VfxSystemComponent>(dstEnt, *vfx);
        if (const auto* snd  = m_registry.try_get<SoundComponent>(srcEnt))       dst.m_registry.emplace<SoundComponent>(dstEnt, *snd);
        if (const auto* sg   = m_registry.try_get<ScreenGuiComponent>(srcEnt))   dst.m_registry.emplace<ScreenGuiComponent>(dstEnt, *sg);
        if (const auto* phys = m_registry.try_get<PhysicsBodyComponent>(srcEnt)) dst.m_registry.emplace<PhysicsBodyComponent>(dstEnt, *phys);
        if (const auto* lc   = m_registry.try_get<LightingComponent>(srcEnt))    dst.m_registry.emplace<LightingComponent>(dstEnt, *lc);
        if (const auto* ss   = m_registry.try_get<SoundServiceComponent>(srcEnt))dst.m_registry.emplace<SoundServiceComponent>(dstEnt, *ss);
        if (const auto* sc   = m_registry.try_get<ScriptComponent>(srcEnt))      dst.m_registry.emplace<ScriptComponent>(dstEnt, *sc);
        if (const auto* attr = m_registry.try_get<AttributesComponent>(srcEnt))  dst.m_registry.emplace<AttributesComponent>(dstEnt, *attr);
        if (const auto* tags = m_registry.try_get<TagsComponent>(srcEnt))        dst.m_registry.emplace<TagsComponent>(dstEnt, *tags);
    }

    dst.m_dataModel         = mapEnt(m_dataModel);
    dst.m_workspace         = mapEnt(m_workspace);
    dst.m_lighting          = mapEnt(m_lighting);
    dst.m_soundService      = mapEnt(m_soundService);
    dst.m_starterGui        = mapEnt(m_starterGui);
    dst.m_replicatedStorage = mapEnt(m_replicatedStorage);
    dst.m_serverStorage     = mapEnt(m_serverStorage);
    dst.UpdateTransforms();
}

} // namespace velvet
