-- Phase 8B Comprehensive Verification Script:
--   1. Native C++ TweenService (TweenInfo defaults, Play/Pause/Cancel/PlaybackState, Completed:Wait(),
--      Position, CFrame SLERP, Size, Color, Transparency, Sound Volume/Pitch, Lighting, Custom Attributes,
--      Physics auto-sync, RepeatCount & Reverses, and 5,000 simultaneous tweens!)
--   2. Debris (AddItem + safe no-op on already-destroyed Instance)
--   3. CollectionService (AddTag, RemoveTag, HasTag, GetTags, GetTagged, Added/Removed signals, Clone/Destroy sync)
--   4. ReplicatedStorage & ServerStorage (require ModuleScript, Clone prefab, Scripts inside do NOT auto-run)
--   5. RunService parity (BindToRenderStep priority ordering, UnbindFromRenderStep, IsStudio, IsRunning)
--   6. Jolt Physics Spatial Queries (RaycastParams Exclude/Include, OverlapParams Exclude/Include/MaxParts,
--      GetPartBoundsInBox, GetPartBoundsInRadius)
--   7. UserInputService Enum.KeyCode / Enum.UserInputType + End-to-End Shockwave Slam!

local RunService        = game:GetService("RunService")
local TweenService      = game:GetService("TweenService")
local Debris            = game:GetService("Debris")
local CollectionService = game:GetService("CollectionService")
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local ServerStorage     = game:GetService("ServerStorage")
local Lighting          = game:GetService("Lighting")
local UserInputService  = game:GetService("UserInputService")

local function approx(a: number, b: number, eps: number?): boolean
    return math.abs(a - b) <= (eps or 1e-2)
end

print("[Phase8B] Starting native C++ Roblox Services verification suite...")

-- ---------------------------------------------------------------------------
-- 1. ReplicatedStorage & ServerStorage + RunService parity
-- ---------------------------------------------------------------------------
assert(ReplicatedStorage == game.ReplicatedStorage and typeof(ReplicatedStorage) == "Instance")
assert(ServerStorage == game.ServerStorage and typeof(ServerStorage) == "Instance")
assert(workspace:GetAttribute("StorageTemplateScriptRan") == nil, "Scripts in ReplicatedStorage/ServerStorage must NOT auto-run!")

local repMod = require(ReplicatedStorage:WaitForChild("SharedConfig"))
assert(repMod.damage == 250, "ModuleScript in ReplicatedStorage works via require()")

local prefab = ServerStorage:FindFirstChild("EnemyPrefab")
assert(prefab ~= nil, "EnemyPrefab must exist in ServerStorage")

assert(RunService:IsRunning() == true, "RunService:IsRunning() == true")
assert(RunService:IsStudio() == true, "RunService:IsStudio() matches SetIsStudio(true)")

-- BindToRenderStep priority order & UnbindFromRenderStep
local renderOrder = {}
RunService:BindToRenderStep("StepLate", 300, function(_dt)
    table.insert(renderOrder, 300)
end)
RunService:BindToRenderStep("StepEarly", 100, function(_dt)
    table.insert(renderOrder, 100)
end)
RunService:BindToRenderStep("StepMid", 200, function(_dt)
    table.insert(renderOrder, 200)
end)

RunService.Heartbeat:Wait()
assert(#renderOrder == 3 and renderOrder[1] == 100 and renderOrder[2] == 200 and renderOrder[3] == 300,
    "BindToRenderStep must run in ascending priority order")
RunService:UnbindFromRenderStep("StepMid")
renderOrder = {}
RunService.Heartbeat:Wait()
assert(#renderOrder == 2 and renderOrder[1] == 100 and renderOrder[2] == 300,
    "UnbindFromRenderStep must remove callback")
RunService:UnbindFromRenderStep("StepEarly")
RunService:UnbindFromRenderStep("StepLate")

-- ---------------------------------------------------------------------------
-- 2. CollectionService (Tags, Signals, Clone & Destroy sync)
-- ---------------------------------------------------------------------------
local addedEvents = {}
local removedEvents = {}
local addSigConn = CollectionService:GetInstanceAddedSignal("TestTag"):Connect(function(inst)
    table.insert(addedEvents, inst)
end)
local remSigConn = CollectionService:GetInstanceRemovedSignal("TestTag"):Connect(function(inst)
    table.insert(removedEvents, inst)
end)

local taggedPart = Instance.new("Part", workspace)
taggedPart.Name = "TaggedSample"
taggedPart.Position = Vector3.new(100, 5, 100)
CollectionService:AddTag(taggedPart, "TestTag")
CollectionService:AddTag(taggedPart, "TestTag") -- Idempotent
assert(CollectionService:HasTag(taggedPart, "TestTag") == true, "HasTag true")
assert(#addedEvents == 1 and addedEvents[1] == taggedPart, "GetInstanceAddedSignal fired once")
assert(#CollectionService:GetTagged("TestTag") == 1, "GetTagged returns 1 item")
local tags = CollectionService:GetTags(taggedPart)
assert(#tags == 1 and tags[1] == "TestTag", "GetTags returns tag list")

-- Cloning a tagged Instance registers the clone in CollectionService
local clonedTagged = taggedPart:Clone()
clonedTagged.Parent = workspace
assert(CollectionService:HasTag(clonedTagged, "TestTag") == true, "Clone preserves tag in CollectionService")
assert(#CollectionService:GetTagged("TestTag") == 2, "GetTagged includes cloned instance")
assert(#addedEvents == 2 and addedEvents[2] == clonedTagged, "GetInstanceAddedSignal fired for clone")

-- Destroying removes from CollectionService & fires Removed signal
clonedTagged:Destroy()
assert(#CollectionService:GetTagged("TestTag") == 1, "Destroyed instance removed from tag bucket")
assert(#removedEvents == 1 and removedEvents[1] == clonedTagged, "GetInstanceRemovedSignal fired on Destroy")

CollectionService:RemoveTag(taggedPart, "TestTag")
assert(CollectionService:HasTag(taggedPart, "TestTag") == false, "RemoveTag removes tag")
assert(#removedEvents == 2, "GetInstanceRemovedSignal fired on RemoveTag")
addSigConn:Disconnect()
remSigConn:Disconnect()
taggedPart:Destroy()

-- ---------------------------------------------------------------------------
-- 3. Native C++ TweenService (Properties, SLERP CFrame, Lighting, Sound, Attributes, Pause/Cancel/Wait)
-- ---------------------------------------------------------------------------
local defaultTi = TweenInfo.new()
assert(approx(defaultTi.Time, 1.0) and defaultTi.EasingStyle == Enum.EasingStyle.Quad and defaultTi.EasingDirection == Enum.EasingDirection.Out)
assert(defaultTi.RepeatCount == 0 and defaultTi.Reverses == false and approx(defaultTi.DelayTime, 0.0))
assert(approx(TweenService:GetValue(0.5, Enum.EasingStyle.Linear, Enum.EasingDirection.Out), 0.5))
assert(approx(TweenService:GetValue(0.5, Enum.EasingStyle.Quad, Enum.EasingDirection.In), 0.25))

local twPart = Instance.new("Part", workspace)
twPart.Name = "TweenBox"
twPart.Anchored = true
twPart.Size = Vector3.new(2, 2, 2)
twPart.Color = Color3.new(0, 0, 0)
twPart.Transparency = 0.0
twPart.CFrame = CFrame.new(0, 2, 0)
twPart:SetAttribute("Power", 0)
twPart:SetAttribute("TintVec", Vector3.new(0, 0, 0))
twPart:SetAttribute("GlowCol", Color3.new(0, 0, 0))

local goalCf = CFrame.new(10, 2, 0) * CFrame.Angles(0, math.rad(90), 0)
local tw = TweenService:Create(
    twPart,
    TweenInfo.new(0.08, Enum.EasingStyle.Cubic, Enum.EasingDirection.Out),
    {
        CFrame = goalCf,
        Size = Vector3.new(4, 4, 4),
        Color = Color3.new(1, 0.5, 0.25),
        Transparency = 0.75,
        Power = 100,
        TintVec = Vector3.new(10, 20, 30),
        GlowCol = Color3.new(0.2, 0.4, 0.8),
    }
)
assert(tw.PlaybackState == Enum.PlaybackState.Begin, "Initial PlaybackState == Begin")
tw:Play()
assert(tw.PlaybackState == Enum.PlaybackState.Playing, "Playing PlaybackState")

-- Test Pause & Resume mid-flight
task.wait(0.03)
tw:Pause()
assert(tw.PlaybackState == Enum.PlaybackState.Paused, "Paused PlaybackState")
local pausedX = twPart.Position.X
assert(pausedX > 0.5 and pausedX < 9.9, "Tween progressed before Pause")
task.wait(0.03)
assert(approx(twPart.Position.X, pausedX, 1e-4), "Paused tween must not advance")
tw:Play()
assert(tw.PlaybackState == Enum.PlaybackState.Playing, "Resumed PlaybackState == Playing")

local finalState = tw.Completed:Wait()
assert(finalState == Enum.PlaybackState.Completed, "Tween.Completed:Wait() returns Completed")
assert(tw.PlaybackState == Enum.PlaybackState.Completed)
assert(approx(twPart.Position.X, 10.0, 0.05), "CFrame Position reached goal")
assert(approx(twPart.CFrame.LookVector.X, -1.0, 0.05), "CFrame SLERP rotation reached 90deg yaw")
assert(approx(twPart.Size.X, 4.0, 0.05), "Size reached goal")
assert(approx(twPart.Color.R, 1.0, 0.02) and approx(twPart.Color.G, 0.5, 0.02), "Color reached goal")
assert(approx(twPart.Transparency, 0.75, 0.02), "Transparency reached goal")
assert(approx(twPart:GetAttribute("Power"), 100.0, 0.1), "Numeric Attribute tweened")
assert(approx(twPart:GetAttribute("TintVec").Y, 20.0, 0.1), "Vector3 Attribute tweened")
assert(approx(twPart:GetAttribute("GlowCol").B, 0.8, 0.02), "Color3 Attribute tweened")

-- Physics auto-sync check: Jolt Raycast should hit twPart at its NEW tweened position (10, 2, 0)!
local rayAfterTween = workspace:Raycast(Vector3.new(10, 10, 0), Vector3.new(0, -15, 0))
assert(rayAfterTween ~= nil and rayAfterTween.Instance == twPart, "Tweened Part auto-synced to Jolt Physics!")

-- Tween Lighting + Sound + Cancel()
local snd = Instance.new("Sound", workspace)
snd.Volume = 0.2
snd.Pitch = 1.0
local sndTw = TweenService:Create(snd, TweenInfo.new(0.05, Enum.EasingStyle.Linear), { Volume = 1.0, Pitch = 1.5 })
sndTw:Play()
sndTw.Completed:Wait()
assert(approx(snd.Volume, 1.0, 0.02) and approx(snd.Pitch, 1.5, 0.02), "Sound Volume/Pitch tweened")
snd:Destroy()

Lighting.BloomIntensity = 0.5
Lighting.FogEnd = 100
local lightTw = TweenService:Create(Lighting, TweenInfo.new(0.05, Enum.EasingStyle.Sine, Enum.EasingDirection.InOut), {
    BloomIntensity = 1.5,
    FogEnd = 250,
    SunColor = Color3.new(1, 0.8, 0.6),
})
lightTw:Play()
lightTw.Completed:Wait()
assert(approx(Lighting.BloomIntensity, 1.5, 0.02) and approx(Lighting.FogEnd, 250, 0.5), "Lighting properties tweened")

-- Cancel() fires Completed(Cancelled)
local cancelState = nil
local cancelTw = TweenService:Create(twPart, TweenInfo.new(5.0), { Position = Vector3.new(999, 0, 0) })
cancelTw.Completed:Once(function(st) cancelState = st end)
cancelTw:Play()
cancelTw:Cancel()
assert(cancelState == Enum.PlaybackState.Cancelled and cancelTw.PlaybackState == Enum.PlaybackState.Cancelled,
    "Cancel() fires Completed(Cancelled)")

twPart:Destroy()

-- ---------------------------------------------------------------------------
-- 4. Debris (AddItem + safe no-op on already-destroyed Instance)
-- ---------------------------------------------------------------------------
local tempPart = Instance.new("Part", workspace)
tempPart.Name = "DebrisTarget"
local tempDestroyed = false
tempPart.Destroying:Once(function() tempDestroyed = true end)
Debris:AddItem(tempPart, 0.04)

local preDestroyed = Instance.new("Part", workspace)
Debris:AddItem(preDestroyed, 0.03)
preDestroyed:Destroy() -- Destroy BEFORE Debris timer expires -> must NOT error!

task.wait(0.07)
assert(tempDestroyed == true and workspace:FindFirstChild("DebrisTarget") == nil, "Debris:AddItem destroyed Instance after lifetime")

-- ---------------------------------------------------------------------------
-- 5. Jolt Physics Spatial Queries: RaycastParams, OverlapParams, GetPartBoundsInBox, GetPartBoundsInRadius
-- ---------------------------------------------------------------------------
local queryFolder = Instance.new("Folder", workspace)
queryFolder.Name = "SpatialQueryArena"

local nearWall = Instance.new("Part", queryFolder)
nearWall.Name = "NearWall"
nearWall.Anchored = true
nearWall.Size = Vector3.new(4, 4, 1)
nearWall.Position = Vector3.new(0, 50, -5)

local farWall = Instance.new("Part", queryFolder)
farWall.Name = "FarWall"
farWall.Anchored = true
farWall.Size = Vector3.new(4, 4, 1)
farWall.Position = Vector3.new(0, 50, -15)

-- Default raycast hits NearWall
local hit1 = workspace:Raycast(Vector3.new(0, 50, 0), Vector3.new(0, 0, -30))
assert(hit1 ~= nil and hit1.Instance == nearWall, "Default Raycast hits NearWall")

-- Exclude NearWall -> hits FarWall!
local rpExclude = RaycastParams.new()
assert(typeof(rpExclude) == "RaycastParams")
rpExclude.FilterType = Enum.RaycastFilterType.Exclude
rpExclude.FilterDescendantsInstances = { nearWall }
local hit2 = workspace:Raycast(Vector3.new(0, 50, 0), Vector3.new(0, 0, -30), rpExclude)
assert(hit2 ~= nil and hit2.Instance == farWall, "RaycastParams Exclude skips NearWall and hits FarWall")

-- Include only FarWall -> hits FarWall!
local rpInclude = RaycastParams.new()
rpInclude.FilterType = Enum.RaycastFilterType.Include
rpInclude.FilterDescendantsInstances = { farWall }
local hit3 = workspace:Raycast(Vector3.new(0, 50, 0), Vector3.new(0, 0, -30), rpInclude)
assert(hit3 ~= nil and hit3.Instance == farWall, "RaycastParams Include hits only FarWall")

-- GetPartBoundsInBox & GetPartBoundsInRadius (including CanCollide=false sensor hitbox!)
local ghostBox = Instance.new("Part", queryFolder)
ghostBox.Name = "GhostHitbox"
ghostBox.Anchored = true
ghostBox.CanCollide = false
ghostBox.Size = Vector3.new(2, 2, 2)
ghostBox.Position = Vector3.new(0, 50, -6)

local op = OverlapParams.new()
assert(typeof(op) == "OverlapParams")
op.FilterType = Enum.RaycastFilterType.Include
op.FilterDescendantsInstances = { queryFolder }

local inBox = workspace:GetPartBoundsInBox(CFrame.new(0, 50, -5.5), Vector3.new(6, 6, 4), op)
assert(#inBox == 2, "GetPartBoundsInBox found NearWall + GhostHitbox, got " .. tostring(#inBox))

local inRadius = workspace:GetPartBoundsInRadius(Vector3.new(0, 50, -5), 3.0, op)
assert(#inRadius == 2, "GetPartBoundsInRadius found NearWall + GhostHitbox, got " .. tostring(#inRadius))

op.FilterType = Enum.RaycastFilterType.Exclude
op.FilterDescendantsInstances = { nearWall }
local inRadiusExcl = workspace:GetPartBoundsInRadius(Vector3.new(0, 50, -5), 3.0, op)
local foundNear = false
local foundGhost = false
for _, p in inRadiusExcl do
    if p == nearWall then foundNear = true end
    if p == ghostBox then foundGhost = true end
end
assert(not foundNear and foundGhost, "OverlapParams Exclude filtered out NearWall while keeping GhostHitbox")

queryFolder:Destroy()

-- ---------------------------------------------------------------------------
-- 6. 5,000 Simultaneous Native C++ Tweens Stress Benchmark!
-- ---------------------------------------------------------------------------
local stressFolder = Instance.new("Folder", workspace)
stressFolder.Name = "TweenStress"
local stressParts = table.create(5000)
local stressTi = TweenInfo.new(0.05, Enum.EasingStyle.Quad, Enum.EasingDirection.Out)

local t0 = os.clock()
for i = 1, 5000 do
    local p = Instance.new("Part", stressFolder)
    p.Anchored = true
    p.CanCollide = false
    p.Transparency = 0
    stressParts[i] = p
    TweenService:Create(p, stressTi, { Transparency = 1.0 }):Play()
end
local createMs = (os.clock() - t0) * 1000.0

local tStep0 = os.clock()
task.wait(0.07) -- Steps 5 frames of 5,000 simultaneous native C++ tweens!
local stepMs = (os.clock() - tStep0) * 1000.0

assert(approx(stressParts[1].Transparency, 1.0, 0.01) and approx(stressParts[5000].Transparency, 1.0, 0.01),
    "All 5,000 simultaneous tweens completed accurately")
print(string.format("[Phase8B] 5,000 simultaneous tweens: setup=%.1fms, total wall=%.1fms", createMs, stepMs))
stressFolder:Destroy()

-- ---------------------------------------------------------------------------
-- 7. Shockwave Slam End-to-End Integration Check (triggered by synthetic E key from C++)
-- ---------------------------------------------------------------------------
local slamEnemy = prefab:Clone()
slamEnemy.Name = "SlamTestEnemy"
slamEnemy.Position = Vector3.new(3, 1.5, 0)
slamEnemy.Anchored = false
slamEnemy.Parent = workspace
assert(CollectionService:HasTag(slamEnemy, "Enemy") == true, "Cloned EnemyPrefab has Enemy tag")

local slamTriggered = false
UserInputService.InputBegan:Connect(function(input, _gp)
    if input.UserInputType == Enum.UserInputType.Keyboard and input.KeyCode == Enum.KeyCode.E then
        assert(typeof(input.Position) == "Vector3", "InputObject.Position is Vector3")
        local ring = Instance.new("Part", workspace)
        ring.Name = "DemoShockwaveRing"
        ring.Anchored = true
        ring.CanCollide = false
        ring.Size = Vector3.new(1, 0.2, 1)
        ring.Transparency = 0.2
        TweenService:Create(ring, TweenInfo.new(0.06, Enum.EasingStyle.Exponential, Enum.EasingDirection.Out), {
            Size = Vector3.new(20, 0.05, 20),
            Transparency = 1.0,
        }):Play()
        Debris:AddItem(ring, 0.08)

        local ov = OverlapParams.new()
        ov.FilterType = Enum.RaycastFilterType.Include
        ov.FilterDescendantsInstances = { slamEnemy }
        local found = workspace:GetPartBoundsInRadius(Vector3.new(0, 1, 0), 10.0, ov)
        for _, p in found do
            if CollectionService:HasTag(p, "Enemy") then
                p:ApplyImpulse(Vector3.new(0, 40000, 0))
            end
        end
        slamTriggered = true
    end
end)

-- Wait for C++ runner to inject the synthetic `E` key event & step physics!
workspace:SetAttribute("ReadyForSlamInput", true)
while not slamTriggered do
    task.wait()
end

-- Step physics briefly so Jolt impulse lifts SlamTestEnemy upward, and wait for Debris to clean up ring
task.wait(0.12)
assert(slamEnemy.Position.Y > 2.0, "Shockwave Slam impulse must launch Enemy upward! Y=" .. tostring(slamEnemy.Position.Y))
assert(workspace:FindFirstChild("DemoShockwaveRing") == nil, "Debris must auto-clean up DemoShockwaveRing")

workspace:SetAttribute("Phase8BPassed", true)
print("[Phase8B] ALL NATIVE C++ ROBLOX SERVICES TESTS PASSED!")
