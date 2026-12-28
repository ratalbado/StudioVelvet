-- Phase 8B Demo: Anime Shockwave Slam!
-- Press [E] in Play Mode to trigger a glowing anime shockwave slam:
--   * Tweens expanding glowing rings + HDR Bloom flash in native C++ (TweenService)
--   * Queries nearby parts with Jolt Physics sphere overlap (Workspace:GetPartBoundsInRadius)
--   * Filters targets tagged "Enemy" (CollectionService) & launches them with Jolt impulses
--   * Spawns GPU impact VFX (VfxService) + 3D audio (SoundService)
--   * Auto-cleans up every temporary effect via Debris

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

local SLAM_RADIUS   = 14.0
local SLAM_COOLDOWN = 1.2
local lastSlamTime  = -10.0

local function SpawnShockwaveRing(origin: Vector3, startColor: Color3, endColor: Color3, maxDiameter: number, duration: number, delaySec: number)
    local ring
    if ringTemplate then
        ring = ringTemplate:Clone()
    else
        ring = Instance.new("Part")
        ring.Anchored = true
        ring.CanCollide = false
    end

    ring.Name = "ShockwaveRing"
    ring.Anchored = true
    ring.CanCollide = false
    ring.Color = startColor
    ring.Transparency = 0.15
    ring.Size = Vector3.new(1.5, 0.28, 1.5)
    ring.CFrame = CFrame.new(origin + Vector3.new(0, 0.25, 0))
    ring.Parent = workspace

    local info = TweenInfo.new(duration, Enum.EasingStyle.Exponential, Enum.EasingDirection.Out, 0, false, delaySec)
    local goal = {
        Size = Vector3.new(maxDiameter, 0.08, maxDiameter),
        Transparency = 1.0,
        Color = endColor,
        CFrame = CFrame.new(origin + Vector3.new(0, 0.65, 0)) * CFrame.Angles(0, math.rad(135), 0),
    }

    local tw = TweenService:Create(ring, info, goal)
    tw:Play()
    Debris:AddItem(ring, duration + delaySec + 0.1)
    return tw
end

local function TriggerShockwaveSlam()
    local now = os.clock()
    if now - lastSlamTime < SLAM_COOLDOWN then
        return
    end
    lastSlamTime = now

    local origin = hero and hero.Position or Vector3.new(0, 0.5, 0)
    if hero then
        hero:PlayAnimation("Attack", 0.08, 1.35, false)
    end

    -- Short anime wind-up before ground impact
    task.wait(0.10)

    -- 1. Expanding dual neon shockwave rings (native C++ TweenService + Debris cleanup)
    SpawnShockwaveRing(origin, Color3.fromHex("#38e8ff"), Color3.fromHex("#7c4dff"), SLAM_RADIUS * 1.9, 0.55, 0.0)
    SpawnShockwaveRing(origin, Color3.fromHex("#ff4fd8"), Color3.fromHex("#ffe066"), SLAM_RADIUS * 1.3, 0.45, 0.06)

    -- 2. Brief HDR Bloom flash via TweenService (reverses automatically)
    local bloomFlash = TweenService:Create(
        Lighting,
        TweenInfo.new(0.18, Enum.EasingStyle.Quad, Enum.EasingDirection.Out, 0, true),
        { BloomIntensity = 1.45 }
    )
    bloomFlash:Play()

    -- 3. GPU impact VFX + 3D spatial boom sound
    local boom = VfxService:SpawnPreset("ImpactExplosion", CFrame.new(origin + Vector3.new(0, 0.5, 0)))
    if boom then
        boom:SetParam("SlashColor", Color3.fromRGB(80, 225, 255))
        boom:SetParam("GlowPower", 5.2)
        Debris:AddItem(boom, 2.5)
    end
    SoundService:PlayOneShot("assets/audio/impact_boom.wav", 1.0, 0.92, origin)

    -- 4. Jolt Physics spherical AoE query excluding hero & baseplate
    local overlap = OverlapParams.new()
    overlap.FilterType = Enum.RaycastFilterType.Exclude
    local ignoreList = {}
    if hero then table.insert(ignoreList, hero) end
    local baseplate = workspace:FindFirstChild("Baseplate")
    if baseplate then table.insert(ignoreList, baseplate) end
    overlap.FilterDescendantsInstances = ignoreList

    local nearbyParts = workspace:GetPartBoundsInRadius(origin, SLAM_RADIUS, overlap)
    local hitCount = 0

    for _, part in nearbyParts do
        if CollectionService:HasTag(part, "Enemy") then
            hitCount += 1

            -- Flash enemy white-hot then back to its original color via TweenService
            local flash = TweenService:Create(
                part,
                TweenInfo.new(0.22, Enum.EasingStyle.Sine, Enum.EasingDirection.Out, 0, true),
                { Color = Color3.fromRGB(255, 255, 255) }
            )
            flash:Play()

            -- Launch radially outward + skyward using Jolt Physics impulse!
            local delta = part.Position - origin
            local horiz = Vector3.new(delta.X, 0, delta.Z)
            local dir = (horiz.Magnitude > 0.01) and horiz.Unit or Vector3.xAxis
            local volume = part.Size.X * part.Size.Y * part.Size.Z
            local impulse = (dir * 14.0 + Vector3.new(0, 18.0, 0)) * (volume * 1000.0)
            part:ApplyImpulse(impulse)
        end
    end

    print(string.format("[ShockwaveSlam] Impact! Launched %d tagged Enemy part(s) within %.0f studs.", hitCount, SLAM_RADIUS))
end

UserInputService.InputBegan:Connect(function(input, gameProcessed)
    if gameProcessed then return end
    if input.UserInputType == Enum.UserInputType.Keyboard and input.KeyCode == Enum.KeyCode.E then
        TriggerShockwaveSlam()
    end
end)

print("[ShockwaveSlam] Ready! Press [E] to unleash Anime Shockwave Slam on tagged 'Enemy' parts.")
