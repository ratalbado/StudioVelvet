#pragma once

namespace velvet {

// Compact AI context prompt copied by "Help -> Copy AI Prompt" in StudioVelvet
// and auto-generated as AI_CONTEXT.md inside every new Phase 6A project.
inline constexpr const char* kAiContextMarkdown = R"MD(# StudioVelvet — AI Scripting Context (Standard Roblox Luau)

Write **standard Roblox Luau** for **StudioVelvet** (C++20 + Luau 0.750 + Jolt Physics + Ozz Skeletal Animation + RmlUi HUD).
All gameplay scripts run natively in a single local runtime (`StudioVelvet` Play Mode & exported standalone `VelvetPlayer` `.exe`).

## Globals & Coroutine Scheduler
- `game`, `workspace` (and `Workspace`), `script` (`script.Parent` works in every `Script` & `ModuleScript`), `shared`, `_G`
- `print(...)`, `warn(...)`, `tick()`, `os.clock()`, `typeof(x)` (Roblox-exact: `"Instance"`, `"Vector3"`, `"Vector2"`, `"CFrame"`, `"Color3"`, `"TweenInfo"`, `"EnumItem"`, `"RBXScriptSignal"`, `"RBXScriptConnection"`, `"RaycastParams"`, `"OverlapParams"`, etc.)
- `require(moduleScript)` — evaluates once per Play session, caches returned table/function, supports yielding inside ModuleScripts, clears cache on Stop.
- `task.wait(seconds?)` (returns actual elapsed dt), `task.spawn(fnOrThread, ...)`, `task.defer(fnOrThread, ...)`, `task.delay(seconds, fnOrThread, ...)`, `task.cancel(thread)`
- Legacy aliases `wait`, `spawn`, `delay` map to `task.*`.
- Every `RBXScriptSignal` supports `:Connect(fn)` (returns `RBXScriptConnection` with `:Disconnect()` and `.Connected`), `:Once(fn)`, and `:Wait()`.

## Supported Roblox Services (`game:GetService(...)`)
- **Workspace** (`workspace`):
  - `workspace.CurrentCamera` (`.CFrame`, `.Position`, `.FieldOfView`)
  - `workspace:Raycast(origin, direction, raycastParams?)` -> `{ Instance, Position, Normal, Distance } | nil`
  - `workspace:GetPartBoundsInBox(cframe, size, overlapParams?)` -> `{ Instance }` (Jolt Physics OBB overlap)
  - `workspace:GetPartBoundsInRadius(position, radius, overlapParams?)` -> `{ Instance }` (Jolt Physics sphere overlap)
  - `RaycastParams.new()` & `OverlapParams.new()` (`.FilterDescendantsInstances`, `.FilterType = Enum.RaycastFilterType.Exclude | Include`, `.MaxParts`, `.RespectCanCollide`, `:AddToFilter(instOrTable)`)
- **Terrain** (`workspace.Terrain`, at most one): ground made in Studio's `Terrain` tab (sculpt, paint Grass/Sand/Rock/Snow, generate), stored in `assets/terrain/<scene>.terrain`. Unlike Roblox it is a height map: no caves, no voxels, no `FillBlock`.
  - `workspace.Terrain:GetHeightAt(x, z)` -> world Y of the ground, `:GetNormalAt(x, z)` -> `Vector3` (outside the terrain: its nearest edge). Both are cheap, call them as often as you like instead of a downward `Raycast`.
  - `:SetWaterLevel(y)` or `.WaterLevel` (world Y, tweenable), `.WaterEnabled`; read-only `.WorldSize` (side length, centered on `.Position`) and `.MaxHeight`
  - `workspace:Raycast` and `.Touched` return the `Terrain` like a Part; `GetPartBoundsInBox`/`Radius` never do. The water is only a picture: to float or swim, compare a Part's `Position.Y` with `WaterLevel`.
- **TweenService** (native C++ flat-array stepper — thousands of tweens at 60 FPS, zero GC):
  - `TweenInfo.new(time?, easingStyle?, easingDirection?, repeatCount?, reverses?, delayTime?)` (defaults: `1, Quad, Out, 0, false, 0`)
  - `local tw = TweenService:Create(instance, tweenInfo, goalTable)` -> `tw:Play()`, `tw:Pause()`, `tw:Cancel()`, `tw.PlaybackState` (`Enum.PlaybackState.*`), `tw.Completed` (`RBXScriptSignal`)
  - `TweenService:GetValue(alpha, easingStyle, easingDirection)`
  - Tweenable properties: `Position`, `CFrame` (SLERP + lerp), `Size`, `Color`, `Transparency`, `Volume`, `Pitch`, `WaterLevel` (Terrain), `Lighting` properties (`SunDirection`, `SunColor`, `ShadowColor`, `AmbientColor`, `RimColor`, `RimStrength`, `OutlineThickness`, `OutlineColor`, `FogStart`, `FogEnd`, `FogColor`, `BloomThreshold`, `BloomIntensity`), and custom numeric / `Vector2` / `Vector3` / `Color3` / `CFrame` Attributes! Physics bodies auto-sync.
- **Debris**:
  - `Debris:AddItem(instance, lifetime?)` (default `10s`, safe no-op if already destroyed)
- **CollectionService**:
  - `AddTag(inst, tag)`, `RemoveTag(inst, tag)`, `HasTag(inst, tag)`, `GetTags(inst)`, `GetTagged(tag)`
  - `GetInstanceAddedSignal(tag)`, `GetInstanceRemovedSignal(tag)` (plus `inst:AddTag/RemoveTag/HasTag/GetTags`)
- **RunService**:
  - `Heartbeat`, `RenderStepped`, `Stepped`
  - `BindToRenderStep(name, priority, fn)`, `UnbindFromRenderStep(name)`
  - `IsStudio()`, `IsRunning()`, `IsClient()`, `IsServer()`
- **UserInputService**:
  - `InputBegan:Connect(function(input, gameProcessed) ... end)`, `InputEnded`, `MouseMoved:Connect(function(dx, dy) ... end)`
  - `input.KeyCode` (`Enum.KeyCode.*`), `input.UserInputType` (`Enum.UserInputType.*`), `input.Position` (`Vector3`)
  - `IsKeyDown(Enum.KeyCode.*)`, `IsMouseButtonDown(Enum.UserInputType.*)`, `GetMouseLocation()` (`Vector2`), `MouseBehavior` (`"Default"` / `"LockCenter"` or `Enum.MouseBehavior.*`)
- **ReplicatedStorage** & **ServerStorage**:
  - Standard container services for `ModuleScript`s, prefab templates to `:Clone()`, and VFX presets. Scripts inside them do NOT auto-run.
- **Lighting**:
  - `SunDirection`, `SunColor`, `ShadowColor`, `AmbientColor`, `CelSteps` (2–4), `CelSmoothness`, `RimColor`, `RimStrength`, `OutlineEnabled`, `OutlineThickness`, `OutlineColor`, `ShadowsEnabled`, `FogEnabled`, `FogStart`, `FogEnd`, `FogColor`, `BloomEnabled`, `BloomThreshold`, `BloomIntensity`, `ClockTime`, `SunIntensity`, `Exposure`, `AutoExposure` (0..1, adapts like an eye), `CloudCoverage`, `CloudGroundShadows` (0..1), `ColorBleeding` (light bouncing between surfaces), `RoundedEdges` (0..1), `GrassEnabled` (real 3D grass on everything made of Grass, off by default; looks never change it), `GrassHeight` (meters), `GrassTint` + `GrassTintStrength` (0..1), `CloudBank` (0..1, more clouds at the horizon), `UnderwaterSunbeams` (0..4), `WaterSurfaceY` (for `Underwater`; Water Parts and terrain lakes turn it on by themselves when the camera is in them), `WindDirection`
  - `LightingPresets.Apply("Natural", seconds?)` (realistic) or `"FrutigerAero"`, `"Aqua"`, `"Anime"`, `"Cyber"`, `"Sunset"`, `"Noir"`, `"Studio"`
- **SoundService**:
  - `MasterVolume`, `BGMVolume`, `SFXVolume`, `VoiceVolume`
  - `SoundService:PlayOneShot(audioPath, volume?, pitch?, positionOrCFrame?)`
- **StarterGui**: holds `ScreenGui` instances (see RmlUi superpowers below).

## Instances, Tree, Attributes & Events
- `Instance.new(className, parent?)`: `"Part"`, `"MeshPart"`, `"Folder"`, `"Script"`, `"ModuleScript"`, `"VfxSystem"`, `"Sound"`, `"ScreenGui"`, `"Terrain"` (flat, only if there is none yet)
- Methods: `:Clone()` (deep-clone with `Parent = nil`), `:Destroy()`, `:WaitForChild(name, timeout?)`, `:FindFirstChild(name, recursive?)`, `:FindFirstChildOfClass(cls)`, `:FindFirstChildWhichIsA(cls, recursive?)`, `:FindFirstAncestor*`, `:GetChildren()`, `:GetDescendants()`, `:ClearAllChildren()`, `:GetFullName()`, `:IsA(cls)`, `:IsDescendantOf(ancestor)`
- Attributes: `:GetAttribute(k)`, `:SetAttribute(k, v)`, `:GetAttributes()` (bool, number, string, Vector2, Vector3, Color3, CFrame; `nil` deletes)
- Events: `.ChildAdded`, `.ChildRemoved`, `.Destroying`, `.AttributeChanged`, `:GetPropertyChangedSignal(propName)`, `:GetAttributeChangedSignal(attrName)`, `.Touched` (on Parts/MeshParts)
- Part/MeshPart Properties: `Name`, `ClassName`, `Parent`, `Position`, `CFrame`, `Rotation`/`Orientation`, `Size`, `Color`, `Transparency` (0..1), `Material` (e.g. `"Brick"` or `Enum.Material.Brick`: `Plastic`, `SmoothPlastic`, `Wood`, `WoodPlanks`, `Brick`, `Cobblestone`, `Concrete`, `Granite`, `Marble`, `Slate`, `Rock`, `Asphalt`, `Grass`, `Dirt`, `Sand`, `Snow`, `Foliage`, `Fabric`, `Metal`, `BrushedMetal`, `DiamondPlate`, `CorrodedMetal`, `Chrome`, `Glass`, `Ice`, `Water`, `Neon`, `GlossyAero`, `SoapBubble`; Grass grows blades with `Lighting.GrassEnabled`, Foliage grows leaves), `Shape` (`Enum.PartType.*`), `Anchored`, `CanCollide`, `Friction`, `Restitution`, `AssemblyLinearVelocity`/`Velocity`, `AssemblyAngularVelocity`, `Locked`
- Sound Properties & Methods: `AudioPath`, `Volume`, `Pitch`, `Looped`, `Playing`, `PlayOnStart`, `Spatial3D`, `MinDistance`, `MaxDistance`, `Group` (`"BGM"`/`"SFX"`/`"Voice"`), `:Play()`, `:Stop()`, `:Pause()`, `:IsPlaying()`

## Datatypes & Enums
- `Vector3` (`.new`, `.zero`, `.one`, `.xAxis/.yAxis/.zAxis`, `.X/.Y/.Z`, `.Magnitude`, `.Unit`, `:Dot`, `:Cross`, `:Lerp`, `:FuzzyEq`, `:Abs/:Floor/:Ceil/:Sign/:Min/:Max/:Angle`, `+ - * / // -v ==`)
- `Vector2` (`.new`, `.zero`, `.one`, `.xAxis/.yAxis`, `.X/.Y`, `.Magnitude`, `.Unit`, `:Dot`, `:Cross`, `:Lerp`, `:FuzzyEq`, `:Abs/:Floor/:Ceil/:Sign/:Min/:Max/:Angle`, `+ - * / // -v ==`)
- `CFrame` (`.identity`, `.new` 0/1/2/3/7/12 args, `.lookAt(pos, target, up?)`, `.Angles`, `.fromEulerAnglesXYZ`, `.fromEulerAnglesYXZ`, `.fromOrientation`, `.fromAxisAngle`, `.fromMatrix`, `.Position/.p`, `.X/.Y/.Z`, `.LookVector/.RightVector/.UpVector/.Rotation`, `* CFrame`, `* Vector3`, `+ Vector3`, `- Vector3`, `:Inverse`, `:Lerp`, `:ToWorldSpace`, `:ToObjectSpace`, `:PointToWorldSpace`, `:PointToObjectSpace`, `:VectorToWorldSpace`, `:VectorToObjectSpace`, `:GetComponents`, `:ToEulerAnglesXYZ`, `:ToEulerAnglesYXZ`, `:FuzzyEq`)
- `Color3` (`.new`, `.fromRGB`, `.fromHSV`, `.fromHex`, `.R/.G/.B`, `:Lerp`, `:ToHSV`, `:ToHex`)
- `TweenInfo` (`.new`, `.Time`, `.EasingStyle`, `.EasingDirection`, `.RepeatCount`, `.Reverses`, `.DelayTime`)
- `Enum`: `EasingStyle` (`Linear`, `Sine`, `Back`, `Quad`, `Quart`, `Quint`, `Bounce`, `Elastic`, `Exponential`, `Circular`, `Cubic`), `EasingDirection` (`In`, `Out`, `InOut`), `PlaybackState` (`Begin`, `Delayed`, `Playing`, `Paused`, `Completed`, `Cancelled`), `KeyCode` (`A`–`Z`, `Zero`–`Nine`, `Space`, `LeftShift`, `RightShift`, `LeftControl`, `RightControl`, `LeftAlt`, `RightAlt`, `Tab`, `Escape`, `Return`, `Backspace`, `Up`/`Down`/`Left`/`Right`, `F1`–`F12`, `Unknown`), `UserInputType` (`Keyboard`, `MouseButton1`, `MouseButton2`, `MouseButton3`, `MouseMovement`, `MouseWheel`, `None`), `RaycastFilterType` (`Exclude`, `Include`), `PartType` (`Block`, `Ball`, `Cylinder`, `Wedge`), `MouseBehavior` (`Default`, `LockCenter`, `LockCurrentPosition`).

## StudioVelvet Extra Superpowers
- **Physics Impulse**: `part:ApplyImpulse(Vector3)` (Jolt Physics impulse on unanchored `Part`/`MeshPart`; mass scales with volume ~1000/stud^3)
- **VfxService (Particles, Ribbons, Beams, Mesh VFX)**:
  - `local vfx = VfxService:SpawnPreset(name, cframeOrPos)` plays once and removes itself. `name` is a file in `assets/vfx/` (with or without folder and extension) or a built-in one: `"Fireball"`, `"Explosion"`, `"Campfire"`, `"Smoke"`, `"HealingAura"`, `"MagicCircle"`, `"Portal"`, `"Sparkles"`, `"Lightning"`, `"SwordSlash"`, `"EnergySlash"`, `"DustPuff"`, `"SoapBubbles"`, `"UnderwaterBubbles"`, `"WaterSplash"`, `"WaterMotes"`, `"Rain"`, `"Snow"`, `"Fireflies"`, `"DriftingLeaves"`, `"Fireworks"`, `"Confetti"`, `"CoinPickup"`, `"LightRibbons"`, `"BokehLights"`
  - The look of the whole effect: `vfx.Size`, `vfx.Speed`, `vfx.Amount`, `vfx.Brightness` (numbers, 1 = as it was made, not a Vector3) and `vfx.Tint` (Color3, all colors turn into this one; `vfx.TintStrength` 0 to 1, 0 = original colors). Example: `local fire = VfxService:SpawnPreset("Fireball", pos); fire.Size = 2; fire.Tint = Color3.fromRGB(60, 120, 255)`. `TweenService:Create(vfx, info, {...})` can move all of them slowly
  - `vfx:Play()`, `vfx:Stop()` (living particles fade out), `vfx:Clear()`, `vfx:Burst(count, layerName?)`, `vfx:SetLayerEnabled(layerName, bool)`
  - `vfx:SetParam(name, number | Vector3 | Color3)` drives the parameter names set in the VFX Studio, e.g. `"Color"` of Lightning, `"Tint"` of HealingAura, `"SlashColor"` of SwordSlash. Custom .frag files get them as `uParam_<name>`
  - `vfx:SetTarget(instance | Vector3 | nil)` is where beams end and what attractors on "Target" pull to; an Instance is followed while it moves
  - `Instance.new("VfxSystem", part)` with `.PresetPath`, `.Looping`, `.Playing`, `.AttachBone` for effects that stay
- **Skeletal Animation (Ozz on MeshPart)**:
  - `meshPart:PlayAnimation(clipName, fadeSec?, speed?, looped?)`, `meshPart:StopAnimation(fadeSec?)`, `meshPart:GetAnimations()`, `meshPart:SetAnimationSpeed(speed)`
- **RmlUi HUD (`ScreenGui` under `StarterGui`)**:
  - Uses HTML/CSS `.rml`/`.rcss` documents (do NOT use `Instance.new("TextLabel")` or `Frame` — manipulate element IDs in `ScreenGui`):
  - `hud:SetText(id, text)`, `hud:SetProperty(id, cssProp, val)`, `hud:SetClass(id, className, active)`, `hud:SetVisible(id, visible)`
  - `hud:OnClick(id, fn)` / `hud:OnHover(id, fn)` (return `RBXScriptConnection`)
- **Graphics `Settings` global**:
  - `Settings.SetQuality("Potato"|"Low"|"Medium"|"High")`, `.RenderScale`, `.ShadowsEnabled`, `.BloomEnabled`, `.OutlinesEnabled`, `.MaxParticles`, `.VSync`, `.Fullscreen`
- **Sandboxed File I/O**: `fs.readFile(relPath)`, `fs.writeFile(relPath, data)` (project folder only)

## Guidelines for Generating Code
- Prefer `TweenService`, `Debris`, `CollectionService`, `task.*`, and `workspace:GetPartBoundsInRadius`/`Box`/`Raycast` over manual polling loops.
- Do not use `Players.LocalPlayer`, `RemoteEvent`, `Humanoid`, or `Instance.new("Frame")`; target `Workspace` parts/MeshParts, `CollectionService` tags, `UserInputService`, `VfxService`, and `StarterGui` RmlUi `ScreenGui`s directly.
)MD";

} // namespace velvet
