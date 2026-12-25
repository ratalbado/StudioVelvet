-- Phase 8A Core Roblox-Compatible Luau Runtime Verification Script
-- Verifies:
--   1. TaskScheduler: task.wait, task.spawn, task.defer, task.delay, task.cancel + legacy wait/spawn/delay
--   2. Signals: Connect, Disconnect, Connected, Once, Wait()
--   3. Per-Script env (`script`, `script.Parent`), `workspace`, `warn`, `tick`, `os.clock`, `typeof`, `require(ModuleScript)`
--   4. Instance Tree: Clone(), WaitForChild(name, timeout?), FindFirstChild*, GetChildren, GetDescendants,
--      IsA, IsDescendantOf, GetAttribute/SetAttribute/GetAttributes, ChildAdded/ChildRemoved/Destroying/GetPropertyChangedSignal
--   5. Enum Registry + Full Math Datatypes: Vector3, Vector2, Color3, CFrame.lookAt, TweenInfo

local RunService = game:GetService("RunService")

local function approx(a: number, b: number, eps: number?): boolean
    return math.abs(a - b) <= (eps or 1e-3)
end

print("[Phase8A] Starting verification suite from script: " .. script.Name)

-- ---------------------------------------------------------------------------
-- 1. Environment, Globals & typeof()
-- ---------------------------------------------------------------------------
assert(script ~= nil, "script global must exist")
assert(script.Parent == workspace, "script.Parent must point to workspace")
assert(workspace == game.Workspace, "lowercase workspace must alias game.Workspace")
assert(typeof(game) == "Instance", "typeof(game) == Instance")
assert(typeof(workspace) == "Instance", "typeof(workspace) == Instance")
assert(typeof(RunService) == "Instance", "typeof(RunService) == Instance")
assert(typeof(Vector3.new(1, 2, 3)) == "Vector3", "typeof(Vector3) == Vector3")
assert(typeof(Vector2.new(3, 4)) == "Vector2", "typeof(Vector2) == Vector2")
assert(typeof(CFrame.new()) == "CFrame", "typeof(CFrame) == CFrame")
assert(typeof(Color3.new(1, 0, 0)) == "Color3", "typeof(Color3) == Color3")
assert(typeof(TweenInfo.new(0.5, Enum.EasingStyle.Sine, Enum.EasingDirection.InOut)) == "TweenInfo", "typeof(TweenInfo) == TweenInfo")
assert(typeof(Enum) == "Enums", "typeof(Enum) == Enums")
assert(typeof(Enum.KeyCode) == "Enum", "typeof(Enum.KeyCode) == Enum")
assert(typeof(Enum.KeyCode.Space) == "EnumItem", "typeof(EnumItem) == EnumItem")
assert(typeof(RunService.Heartbeat) == "RBXScriptSignal", "typeof(Signal) == RBXScriptSignal")
assert(type(tick()) == "number" and tick() > 0, "tick() must return positive number")
assert(type(os.clock()) == "number" and os.clock() >= 0, "os.clock() must return non-negative number")
warn("[Phase8A] warn() smoke check (expected)")

-- ---------------------------------------------------------------------------
-- 2. Enum Registry Parity
-- ---------------------------------------------------------------------------
assert(Enum.EasingStyle.Linear.Name == "Linear" and Enum.EasingStyle.Linear.EnumType == Enum.EasingStyle)
for _, styleName in { "Linear", "Sine", "Back", "Quad", "Quart", "Quint", "Bounce", "Elastic", "Exponential", "Circular", "Cubic" } do
    local item = Enum.EasingStyle[styleName]
    assert(item ~= nil and item.Name == styleName and typeof(item) == "EnumItem", "Missing EasingStyle." .. styleName)
end
for _, dirName in { "In", "Out", "InOut" } do
    assert(Enum.EasingDirection[dirName].Name == dirName, "Missing EasingDirection." .. dirName)
end
for _, keyName in { "A", "Z", "E", "Q", "R", "F", "Zero", "Nine", "Space", "LeftShift", "RightShift", "LeftControl", "Tab", "Escape", "Return", "Up", "Down", "Left", "Right", "F1", "F12" } do
    local item = Enum.KeyCode[keyName]
    assert(item ~= nil and item.Name == keyName and item.EnumType == Enum.KeyCode, "Missing KeyCode." .. keyName)
end
for _, inputType in { "Keyboard", "MouseButton1", "MouseButton2", "MouseButton3", "MouseMovement", "MouseWheel" } do
    assert(Enum.UserInputType[inputType].Name == inputType, "Missing UserInputType." .. inputType)
end
assert(Enum.RaycastFilterType.Exclude.Name == "Exclude" and Enum.RaycastFilterType.Include.Name == "Include")
for _, partType in { "Block", "Ball", "Cylinder", "Wedge" } do
    assert(Enum.PartType[partType].Name == partType, "Missing PartType." .. partType)
end

-- ---------------------------------------------------------------------------
-- 3. Math Datatypes: Vector3, Vector2, Color3, CFrame.lookAt, TweenInfo
-- ---------------------------------------------------------------------------
local v2a = Vector2.new(3, 4)
assert(approx(v2a.Magnitude, 5), "Vector2.Magnitude")
assert(approx(v2a.Unit.X, 0.6) and approx(v2a.Unit.Y, 0.8), "Vector2.Unit")
assert(approx(v2a:Dot(Vector2.new(1, 2)), 11), "Vector2:Dot")
assert(approx(Vector2.xAxis:Cross(Vector2.yAxis), 1), "Vector2:Cross")
assert(Vector2.zero:Lerp(Vector2.new(10, 20), 0.5) == Vector2.new(5, 10), "Vector2:Lerp")

local cHex = Color3.fromHex("#ff8000")
assert(approx(cHex.R, 1, 1e-2) and approx(cHex.G, 128 / 255, 1e-2) and approx(cHex.B, 0, 1e-2), "Color3.fromHex")
assert(cHex:ToHex() == "ff8000", "Color3:ToHex")
local cRgb = Color3.fromRGB(0, 255, 128)
local cLerp = Color3.new(0, 0, 0):Lerp(cRgb, 0.5)
assert(approx(cLerp.G, 0.5, 1e-2), "Color3:Lerp")
local cHsv = Color3.fromHSV(0, 1, 1)
assert(approx(cHsv.R, 1, 1e-2) and approx(cHsv.G, 0, 1e-2), "Color3.fromHSV")

-- CFrame.lookAt + CFrame math
local eye = Vector3.new(0, 5, 10)
local target = Vector3.new(0, 5, 0)
local cfLook = CFrame.lookAt(eye, target)
assert(cfLook.Position == eye, "CFrame.lookAt Position")
assert(approx(cfLook.LookVector.X, 0) and approx(cfLook.LookVector.Y, 0) and approx(cfLook.LookVector.Z, -1), "CFrame.lookAt LookVector")
assert(approx(cfLook.RightVector.X, 1) and approx(cfLook.RightVector.Y, 0) and approx(cfLook.RightVector.Z, 0), "CFrame.lookAt RightVector")
assert(approx(cfLook.UpVector.X, 0) and approx(cfLook.UpVector.Y, 1) and approx(cfLook.UpVector.Z, 0), "CFrame.lookAt UpVector")

local cfRot = CFrame.new(10, 0, 0) * CFrame.Angles(0, math.rad(90), 0)
local cfEuler = CFrame.new(10, 0, 0) * CFrame.fromEulerAnglesXYZ(0, math.rad(90), 0)
assert(cfRot == cfEuler, "CFrame.Angles == CFrame.fromEulerAnglesXYZ")
local worldPt = cfRot * Vector3.new(0, 0, -5)
assert(approx(worldPt.X, 5, 1e-2) and approx(worldPt.Z, 0, 1e-2), "CFrame * Vector3")
local cfOffset = cfRot + Vector3.new(1, 2, 3)
assert(approx(cfOffset.X, 11) and approx(cfOffset.Y, 2) and approx(cfOffset.Z, 3), "CFrame + Vector3")
local cfInv = cfRot:Inverse()
assert((cfRot * cfInv):FuzzyEq(CFrame.identity, 1e-4), "CFrame:Inverse")
local cfLocal = cfRot:ToObjectSpace(cfOffset)
assert(cfRot:ToWorldSpace(cfLocal):FuzzyEq(cfOffset, 1e-4), "CFrame:ToWorldSpace/ToObjectSpace round-trip")
local cfMid = CFrame.new(0, 0, 0):Lerp(CFrame.new(10, 20, 30), 0.5)
assert(cfMid.Position == Vector3.new(5, 10, 15), "CFrame:Lerp")

local ti = TweenInfo.new(2.0, Enum.EasingStyle.Bounce, Enum.EasingDirection.In, 3, true, 0.25)
assert(approx(ti.Time, 2.0) and ti.EasingStyle == Enum.EasingStyle.Bounce and ti.EasingDirection == Enum.EasingDirection.In)
assert(ti.RepeatCount == 3 and ti.Reverses == true and approx(ti.DelayTime, 0.25))

-- ---------------------------------------------------------------------------
-- 4. require(ModuleScript) - single evaluation + caching + child env + yielding module
-- ---------------------------------------------------------------------------
local mathModInst = workspace:FindFirstChild("TestMathModule")
assert(mathModInst ~= nil and mathModInst:IsA("ModuleScript") and mathModInst:IsA("LuaSourceContainer"), "TestMathModule must exist")
local mod1 = require(mathModInst)
local mod2 = require(mathModInst)
assert(mod1 == mod2, "require() must return cached table")
assert(mod1.evalCount == 1, "ModuleScript must evaluate only once per Play session")
assert(mod1.add(19, 23) == 42, "ModuleScript function must work")
assert(mod1.parentName == "Workspace", "script.Parent inside ModuleScript must work")

local asyncModInst = workspace:FindFirstChild("AsyncModule")
assert(asyncModInst ~= nil, "AsyncModule must exist")
local asyncMod = require(asyncModInst)
assert(asyncMod.ready == true and asyncMod.waitedDt > 0, "Yielding ModuleScript must work via require()")

-- ---------------------------------------------------------------------------
-- 5. Instance Tree, Clone(), Attributes & Signals (ChildAdded/ChildRemoved/Destroying/PropertyChanged)
-- ---------------------------------------------------------------------------
local container = Instance.new("Folder")
container.Name = "TestContainer"
container.Parent = workspace

local addedChild = nil
local removedChild = nil
local destroyingFired = false
local nameChangedCount = 0

local addConn = container.ChildAdded:Connect(function(ch)
    addedChild = ch
end)
assert(typeof(addConn) == "RBXScriptConnection" and addConn.Connected == true)

local remConn = container.ChildRemoved:Once(function(ch)
    removedChild = ch
end)
assert(remConn.Connected == true)

local proto = Instance.new("Part")
proto.Name = "ProtoPart"
proto.Position = Vector3.new(1, 2, 3)
proto.Shape = Enum.PartType.Ball
assert(proto.Shape == Enum.PartType.Ball, "Part.Shape Enum.PartType parity")
proto:SetAttribute("Health", 100)
proto:SetAttribute("Tag", "Enemy")
proto:SetAttribute("IsBoss", true)
proto:SetAttribute("SpawnPos", Vector3.new(4, 5, 6))
proto:SetAttribute("Tint", Color3.fromHex("#336699"))
proto:SetAttribute("ScreenOffset", Vector2.new(12, 34))

local subFolder = Instance.new("Folder", proto)
subFolder.Name = "SubData"
local subPart = Instance.new("Part", subFolder)
subPart.Name = "SubWeapon"

local nameConn = proto:GetPropertyChangedSignal("Name"):Connect(function()
    nameChangedCount += 1
end)
proto.Name = "RenamedProto"
assert(nameChangedCount == 1, "GetPropertyChangedSignal('Name') must fire")
nameConn:Disconnect()
assert(nameConn.Connected == false)
proto.Name = "ProtoPart"
assert(nameChangedCount == 1, "Disconnected signal must not fire")

-- Clone() deep-clone with Parent = nil
local cloned = proto:Clone()
assert(cloned ~= nil and cloned ~= proto, "Clone() must return distinct Instance")
assert(cloned.Parent == nil, "Clone() must start with Parent == nil")
assert(cloned.Name == "ProtoPart", "Clone() preserves Name")
assert(cloned:GetAttribute("Health") == 100 and cloned:GetAttribute("Tag") == "Enemy" and cloned:GetAttribute("IsBoss") == true, "Clone() preserves Attributes")
assert(cloned:GetAttribute("SpawnPos") == Vector3.new(4, 5, 6), "Clone() preserves Vector3 Attribute")
assert(cloned:GetAttribute("ScreenOffset") == Vector2.new(12, 34), "Clone() preserves Vector2 Attribute")
local attrs = cloned:GetAttributes()
assert(attrs.Health == 100 and attrs.Tag == "Enemy", "GetAttributes() returns attribute dictionary")
cloned:SetAttribute("Tag", nil)
assert(cloned:GetAttribute("Tag") == nil, "SetAttribute(k, nil) deletes attribute")

local clonedSub = cloned:FindFirstChild("SubWeapon", true)
assert(clonedSub ~= nil and clonedSub ~= subPart, "Clone() deep-clones descendants")
assert(clonedSub:IsDescendantOf(cloned) == true, "Descendant IsDescendantOf cloned root")
assert(cloned:IsDescendantOf(cloned) == false, "Instance is NOT descendant of itself")
assert(cloned:FindFirstChildOfClass("Folder") ~= nil, "FindFirstChildOfClass works")
assert(cloned:FindFirstChildWhichIsA("BasePart", true) == clonedSub, "FindFirstChildWhichIsA recursive works")
assert(#cloned:GetDescendants() == 2, "GetDescendants returns all descendants")

-- Drop cloned instance into container -> fires ChildAdded
cloned.Parent = container
assert(addedChild == cloned, "ChildAdded must fire with cloned Instance")
assert(cloned:IsDescendantOf(workspace) == true, "Cloned part is now descendant of workspace")
addConn:Disconnect()

-- Destroying + ChildRemoved (:Once auto-disconnects)
cloned.Destroying:Once(function()
    destroyingFired = true
end)
cloned:Destroy()
assert(destroyingFired == true, "Destroying event must fire on Destroy()")
assert(removedChild == cloned, "ChildRemoved :Once must fire on Destroy()")
assert(remConn.Connected == false, "Once connection must auto-disconnect after first fire")

-- ---------------------------------------------------------------------------
-- 6. TaskScheduler: task.spawn, task.defer, task.wait, task.delay, task.cancel + legacy aliases
-- ---------------------------------------------------------------------------
local order = {}
task.defer(function()
    table.insert(order, "defer")
end)
task.spawn(function(tag)
    table.insert(order, tag)
end, "spawn")
table.insert(order, "sync")

local cancelledRan = false
local doomed = task.delay(0.03, function()
    cancelledRan = true
end)
task.cancel(doomed)

local delayedVal = 0
task.delay(0.04, function(v)
    delayedVal = v
end, 777)

local legacySpawned = false
spawn(function()
    legacySpawned = true
end)
assert(legacySpawned == true, "legacy spawn() alias must work")

local legacyDelayed = false
delay(0.03, function()
    legacyDelayed = true
end)

-- Yield 1 frame -> deferred task must have already executed at end of previous frame!
local dt1 = task.wait()
assert(dt1 > 0, "task.wait() must return positive elapsed delta time")
assert(order[1] == "spawn" and order[2] == "sync" and order[3] == "defer",
    "Expected spawn -> sync -> defer order, got: " .. table.concat(order, ","))

-- Wait 0.06s -> task.delay and legacy delay must fire, cancelled task must NOT run
local dt2 = task.wait(0.06)
assert(dt2 >= 0.055, "task.wait(0.06) must wait at least ~0.06s, got " .. tostring(dt2))
assert(delayedVal == 777, "task.delay callback must run with arguments")
assert(legacyDelayed == true, "legacy delay() alias must run")
assert(cancelledRan == false, "task.cancel() must prevent delayed thread from running")

local dtLegacy = wait(0.02)
assert(dtLegacy >= 0.015, "legacy wait() alias must yield and return delta time")

-- ---------------------------------------------------------------------------
-- 7. Signal:Wait()
-- ---------------------------------------------------------------------------
local hbDt = RunService.Heartbeat:Wait()
assert(type(hbDt) == "number" and hbDt > 0, "Heartbeat:Wait() must return frame dt")

local waitedPropChanged = false
task.spawn(function()
    container:GetPropertyChangedSignal("Name"):Wait()
    waitedPropChanged = true
end)
container.Name = "UpdatedContainer"
assert(waitedPropChanged == true, "GetPropertyChangedSignal:Wait() must resume when property changes")

local waitedChild = nil
task.spawn(function()
    waitedChild = container.ChildAdded:Wait()
end)
local signalPart = Instance.new("Part", container)
signalPart.Name = "SignalTriggerPart"
assert(waitedChild == signalPart, "ChildAdded:Wait() must return the added child")

-- ---------------------------------------------------------------------------
-- 8. WaitForChild(name, timeout?)
-- ---------------------------------------------------------------------------
-- Immediate return when child already exists
assert(container:WaitForChild("SignalTriggerPart") == signalPart, "WaitForChild returns existing child immediately")

-- Yield until child arrives later
local delayedTarget = nil
task.delay(0.03, function()
    local p = Instance.new("Part")
    p.Name = "LateArrival"
    p.Parent = container
    delayedTarget = p
end)
local foundLate = container:WaitForChild("LateArrival", 1.0)
assert(foundLate ~= nil and foundLate == delayedTarget, "WaitForChild must yield until child is added")

-- Timeout returns nil
local missing = container:WaitForChild("DoesNotExist", 0.04)
assert(missing == nil, "WaitForChild must return nil on timeout")

-- WaitForChild triggered by renaming an existing child
local renamedPart = nil
task.delay(0.02, function()
    local p = Instance.new("Part", container)
    p.Name = "RenamedArrival"
    renamedPart = p
end)
local foundRenamed = container:WaitForChild("RenamedArrival", 1.0)
assert(foundRenamed ~= nil and foundRenamed == renamedPart, "WaitForChild must wake when child is renamed")

-- Circular require() must fail cleanly via pcall without crashing or leaking state
local circA = workspace:FindFirstChild("CircularA")
assert(circA ~= nil, "CircularA ModuleScript must exist")
local okCirc, errCirc = pcall(require, circA)
assert(okCirc == false and string.find(tostring(errCirc), "recursively") ~= nil, "Circular require must raise recursive error")

-- task.cancel() on a coroutine yielded inside Signal:Wait()
local cancelledSignalResumed = false
local sigThread = task.spawn(function()
    container.ChildAdded:Wait()
    cancelledSignalResumed = true
end)
task.cancel(sigThread)
local triggerAfterCancel = Instance.new("Part", container)
triggerAfterCancel.Name = "AfterCancel"
assert(cancelledSignalResumed == false, "Cancelled Signal:Wait() thread must never resume")

-- Leave an intentionally long-running coroutine so C++ test runner can verify clean cancellation on Stop()!
task.delay(999, function()
    error("Cancelled coroutine must NEVER run after Stop()")
end)
task.spawn(function()
    container:WaitForChild("NeverCreated")
end)

-- Mark completion on workspace attribute so C++ harness verifies full pass!
workspace:SetAttribute("Phase8APassed", true)
print("[Phase8A] ALL RUNTIME TESTS PASSED!")
