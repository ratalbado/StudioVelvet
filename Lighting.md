# Lighting Studio

Open **View → Lighting**, or select **Lighting** in Explorer and click **Open Lighting Studio**. Expand a section and drag a value to preview the change. Double-click a numeric field for direct entry. The regular Properties inspector supports search and per-field reset.

## Starter and presets

New baseplate projects use Frutiger Aero with a removable showcase. The toggle adds or removes a folder containing a shallow decorative pool, four edge pieces, six floating bubble Parts, a spotlight for Noir, and a Niagara-style particle emitter. The decorative geometry has collision off. Move any custom children out before removing the folder. The green baseplate is independent of the toggle.

Use **Save Preset** or **Load Preset** with a project-relative name such as `Lagoon.lighting.json`. The file contains the Lighting object. Scene saves also preserve individual lights, surfaces and showcase objects. Choosing Aqua or Noir in the panel also configures the showcase floor or spotlight. The preset file alone does not contain geometry or local lights.

| Preset | Starting point |
| --- | --- |
| Frutiger Aero | Glossy sky reflections, sun flare, bright cyan shadows and aqua bloom |
| Frutiger Aqua (Underwater) | Exponential-squared fog, animated projected caustics and wave refraction |
| Anime HoYoverse | Three lighting bands, warm highlights and independent outlines |
| PGR Cyber Matrix | Indigo atmosphere with cyan rim lighting and bloom |
| Golden Sunset | Low sun, coral sky and warm shafts |
| Dark Horror / Noir | Dark exponential fog, high contrast, low saturation and vignette |

Use a project-relative equirectangular image such as `assets/textures/sky.jpg` for SkyboxTexture. Clear the field to restore procedural clouds. Changing ClockTime or SunAzimuth computes a direction. Setting SunDirection overrides it until the next clock or azimuth change.

## Materials and local lights

Open **Properties → Surface** on a Part or MeshPart. Standard uses the original shape. GlassBubble draws a sphere on a block Part and keeps custom mesh geometry on MeshParts. Set Transparency above zero for translucent glass. GlossyWater animates the normal and uses UV edges for shoreline shimmer. Water tint approximates depth using viewing angle. Environment reflections sample the sky and sun, so nearby objects do not appear in them.

Use Explorer **+** to insert a PointLight or SpotLight. The renderer uses the first 16 enabled lights in the workspace with positive range and brightness. Spotlights point along local negative Z. Rotate them with Transform. Set ReceiveCaustics on objects that should catch the projection below CausticsMaxHeight.

## Animated water caustics

In **View → Lighting → Caustics**, start with Scale 1.4, Speed 0.65 and Intensity 0.32. Increase Scale for smaller cells. A negative Speed reverses the currents and zero freezes the pattern and the surface ripples. Turning off CausticsEnabled removes the projected light while retaining the reflective surface.

Enable ReceiveCaustics on each surface that should catch light and set CausticsMaxHeight just above the pool. The projection follows the sun and respects directional shadows. The height limit applies across the scene, so turn off ReceiveCaustics on unrelated objects like the baseplate. GlossyWater adds surface ripples and view-dependent refraction. A standard material can receive the pattern without looking like water.

The renderer generates one seamless 512 × 512 texture at startup, about 1.33 MiB with mipmaps. It stores wave slopes and the light density from approximate refraction onto a flat plane. Moving samples deform the pattern without rendering a separate caustics pass. Potato uses one current, Low adds a second current and fine ripples, Medium adds a second light pattern, and High adds subtle color separation. This approximates a shallow pool and does not simulate fluid depth or light transport through arbitrary geometry.

## Luau

```lua
local lighting = game.Lighting
local tween = game:GetService("TweenService"):Create(lighting, TweenInfo.new(2), {
    ShadingBlend = 0.8,
    SkyMidColor = Color3.fromRGB(255, 143, 94),
    SunDirection = Vector3.new(-0.8, 0.2, -0.55),
    Exposure = 0.95,
})
tween:Play()

local lamp = Instance.new("SpotLight", workspace)
lamp.Position = Vector3.new(0, 6, 5)
lamp.Color = Color3.fromRGB(110, 240, 255)
lamp.Range = 24
lamp.SpotAngle = 48
lamp.Brightness = 4
```

Tweens interpolate numbers, Color3 and Vector3 linearly on Heartbeat. Use `Cancel()` to stop a tween. New tweens take over overlapping properties. Use direct assignments for switches and strings. The implementation is scoped to Lighting. The property files below contain the Luau names, defaults, and numeric limits. Smoothness aliases Glossiness in Luau.

## Quality and verification

Potato and Low skip shadows, bloom and radial shafts. Potato also skips flare, sharpen, chromatic separation and the finest cloud octave. Medium and High use 9 and 16 radial samples respectively at one quarter of each viewport dimension. All tiers keep full-resolution HUD rendering. Use `Settings.SetQuality("Low")` to change the runtime tier.

The shared core was tested with a hidden OpenGL 3.3 Core context. The checks covered both framebuffer modes, four quality tiers, all six preset round trips, local light creation, scene reload, and lighting tweens. Integrated Intel UHD performance requires a separate hardware test.

Two runs on AMD Radeon Graphics at 1280 x 720 High measured 1.683 and 1.684 ms average GPU frame time, including 0.083 and 0.078 ms for shafts. Each run used 12 warmup frames followed by 90 samples with OpenGL timestamp queries on the starter showcase. These timings exclude the editor UI, CPU simulation, and presentation. Shader and framebuffer smoke tests also ran on an NVIDIA GeForce RTX 3050 Laptop GPU.

## Files changed

Paths are relative to the StudioVelvet repository. Build outputs and temporary diagnostics are excluded.

### Modified

- [editor/ProjectTemplates.cpp](editor/ProjectTemplates.cpp)
- [editor/StudioApp.cpp](editor/StudioApp.cpp)
- [editor/StudioApp.hpp](editor/StudioApp.hpp)
- [editor/StudioEdit.cpp](editor/StudioEdit.cpp)
- [editor/StudioProperties.cpp](editor/StudioProperties.cpp)
- [editor/StudioRibbon.cpp](editor/StudioRibbon.cpp)
- [editor/StudioViewport.cpp](editor/StudioViewport.cpp)
- [engine/ecs/Components.hpp](engine/ecs/Components.hpp)
- [engine/ecs/World.cpp](engine/ecs/World.cpp)
- [engine/project/Project.cpp](engine/project/Project.cpp)
- [engine/render/Framebuffer.cpp](engine/render/Framebuffer.cpp)
- [engine/render/Framebuffer.hpp](engine/render/Framebuffer.hpp)
- [engine/render/SceneRenderer.cpp](engine/render/SceneRenderer.cpp)
- [engine/render/SceneRenderer.hpp](engine/render/SceneRenderer.hpp)
- [engine/scene/SceneSerializer.cpp](engine/scene/SceneSerializer.cpp)
- [engine/script/LuaEngine.cpp](engine/script/LuaEngine.cpp)
- [engine/vfx/VfxSystem.cpp](engine/vfx/VfxSystem.cpp)
- [player/player_main.cpp](player/player_main.cpp)

### Added

- [Lighting.md](Lighting.md)
- [editor/LightingStudio.inl](editor/LightingStudio.inl)
- [engine/ecs/AeroShowcase.hpp](engine/ecs/AeroShowcase.hpp)
- [engine/ecs/Light.inc](engine/ecs/Light.inc)
- [engine/ecs/Lighting.inc](engine/ecs/Lighting.inc)
- [engine/ecs/Surface.inc](engine/ecs/Surface.inc)
- [engine/render/Atmosphere.inl](engine/render/Atmosphere.inl)
- [engine/render/Grading.inl](engine/render/Grading.inl)
