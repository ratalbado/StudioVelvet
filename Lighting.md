# Lighting Studio

Extract the complete Windows ZIP. Run **VelvetPlayer.exe** beside **game.manifest.json** for the animated pool. In **StudioVelvet.exe**, create a baseplate, open **View → Lighting** and select a look. You can also open Lighting Studio from the Lighting service in Explorer. Use the searchable Properties inspector to reset individual fields. Existing scenes retain saved values. Choose **Frutiger Aero** to give an older scene the new look.

New baseplates are empty and start with the realistic Natural preset. **Add Frutiger Aero Showcase** in the Lighting Studio adds scenery that goes with the look: a pool, green hills, soap bubbles of every size, a spotlight for Noir and a star emitter. The geometry has collision disabled. The same button removes the folder and its children, so move custom additions outside the folder first.

**3D Grass** in the ribbon (View and Terrain) and at the top of the Lighting Studio switches real blades of grass on and off. They are off until you turn them on, and choosing a look never changes that.

## Save, load and animate

**Save Preset** and **Load Preset** use a project-relative file such as `Lagoon.lighting.json`. A preset contains the Lighting service. Local lights, materials, models and emitters live in the scene. Selecting Aqua or Noir from the panel also adjusts the showcase baseplate or spotlight. Runtime preset changes affect only Lighting.

| Luau key | Look |
| --- | --- |
| FrutigerAero | Deep blue sky that turns pale cyan, a white cloud bank at the horizon, sun star with lens flare, fresh yellow-green lawns, clear light and soft blue shadows |
| Aqua | Under water: the rippled surface from below, real sunbeams, light that fades with depth, caustics |
| Anime | Three shading bands, warm highlights and outlines |
| Cyber | Indigo sky, cyan rims and bloom |
| Sunset | Low warm sun and coral clouds |
| Noir | Low saturation, dark fog and vignette |
| Studio | Soft shadows against a neutral backdrop |
| Natural | Photorealistic afternoon: real sky light, physically based materials, ACES Filmic |

```lua
local previous = LightingPresets.Save()
assert(LightingPresets.Apply("FrutigerAero"))
Lighting.SunKelvin = 6900
Lighting.CloudCoverage = 0.45
assert(fs.writeFile("Lagoon.lighting.json", LightingPresets.Save()))
assert(LightingPresets.Apply("Sunset", 2.5))
-- From a later event, restore the previous look with LightingPresets.Apply(previous, 1).
```

```lua
local json = fs.readFile("Lagoon.lighting.json")
if json then
    assert(LightingPresets.Apply(json, 1.2))
end
```

Apply accepts a built-in key or JSON. Omit seconds for an instant change. A new transition starts from the current frame, with eased numeric interpolation, spherical sun travel, shortest-path environment rotation and intensity fades. Discrete modes and texture paths switch halfway. A malformed value returns false and leaves the current look intact. A partial JSON object fills missing fields with the defaults in Lighting.inc. GrassEnabled and GrassHeight always stay as the scene has them. Use lower camel case in files, for example `{"sunKelvin":7000,"exposure":1.1,"skyMidColor":[0.03,0.5,1]}`. Use PascalCase for Luau properties.

The C++ LightingConfig alias shares the ECS component. The fields in engine/ecs/Lighting.inc define property names, ranges, defaults, editor groups, scene IO and Luau bindings. The corresponding files for lights and materials are Light.inc and Surface.inc. The shared preset API is declared in engine/scene/SceneSerializer.hpp and implemented in LightingPresets.inl.

## Lighting and optics

- **Sky & Sun** controls the sun, atmospheric scattering and drifting cumulus. ClockTime and SunAzimuth recompute SunDirection. Set SunDirection directly for a custom vector. KelvinEnabled multiplies the chosen SunColor by a temperature tint. SunSize changes the visible disc. SunAngularRadius controls directional shadow softness. Use a project-relative equirectangular SkyboxTexture to replace the procedural sky. EnvironmentRotation rotates the sky and its reflections together.
- **Surface & Shadows** controls ambient bounce, sky reflections, contact occlusion, directional shadow filtering, rim and specular response. ShadingBlend runs from smooth at 0 to cel shading at 1. At ShadingBlend 0 the soft light comes from the real sky, clouds and sunset included. Reflections show the live sky, clouds and sun. On Medium and High, smooth surfaces and water also mirror what is on the screen near them.
- **ColorBleeding** lets light bounce between surfaces near each other on High. **RoundedEdges** softens the sharp edges of Parts. **AutoExposure** adapts to dark and bright places like an eye.
- **Fog & God Rays** supports None, Linear, Exp, Exp2 and Height. HeightFogEnabled can add a separate layer. Shafts sample scene depth toward the projected sun at reduced resolution.
- **Color Grading & FX** includes Vibrant, Neutral, ACES Filmic, AgX, Reinhard and None. The three color wheels adjust shadows, midtones and highlights. White is neutral. Bloom, sparkles, lens flare and chromatic aberration have independent switches.
- Insert a PointLight, SpotLight, AreaLight or EmissiveLight from Explorer. Use Brightness, Color, Range and Falloff per light. SpotAngle and InnerAngle are full cone angles in degrees. Spots and rectangular area lights point along local negative Z. Width and Height set the rectangle. Width also controls the effective size of an emissive source. An emissive material glows independently of a local light.

## Materials, water and bubbles

Choose **Material** in **Properties → Surface**, or set `part.Material = "Wood"` or `Enum.Material.Wood` in a script. It fills in Roughness, Metallic, Clearcoat, ClearcoatRoughness, IOR, Iridescence and the rest, and each can still be changed afterwards.

| Kind | Materials |
| --- | --- |
| Matte | Grass, Dirt, Concrete, Cobblestone, Asphalt, Fabric, Wood, WoodPlanks, Sand, Brick, Rock, Slate, Snow, Foliage |
| Satin | Plastic, SmoothPlastic, BrushedMetal, Metal, DiamondPlate, CorrodedMetal, Marble, Granite |
| Glossy | GlossyAero, Glass, SoapBubble, Chrome, Ice, Water |
| Glowing | Neon |

Matte surfaces have no plastic sheen. Metals reflect in their own color, everything else reflects neutrally and most at grazing angles. Every material is a texture with real relief, made on the graphics card the first time a scene shows it, so there is nothing to download. On Medium and High, Grass can grow single blades and Foliage grows single leaves that move in the wind. GlossyAero is thick candy glass: light gathers at the bottom and a bright window lies on the upper half. With Transparency it becomes a clear globe. GrassEnabled in Lighting turns the blades on, GrassHeight sets how long they are, and GrassTint and GrassTintStrength color every lawn and leaf. Blades grow on block and ball Parts and on Terrain, and leave out spots where other Parts stand. MacroVariation sets how strong they are and NormalStrength how deep. Older scenes and scripts that use SurfaceType, Glossiness, Smoothness, Reflectivity or FresnelStrength keep working.

A Part with its own shader files can write `#include "velvet"` below `#version 330 core` to use the same light, shadows, reflections and fog. engine/render/ShaderLib.hpp lists the functions.

1. Place a Water part above an opaque bed. Start with Transparency at 0. The shader already supplies optical transmission. WaterIOR controls grazing reflections. Absorption and WaterDepthScale set the Beer–Lambert attenuation by channel. Refraction, WaveStrength, MicroRipples and FoamWidth control distortion and shoreline blending.
2. Enable ReceiveCaustics on the bed and submerged objects. Set CausticsMaxHeight just above the waterline. Disable reception on unrelated low surfaces because the height cutoff applies across the scene. Start with CausticsScale 1.4, CausticsSpeed 0.65 and CausticsIntensity 0.32. Negative speed reverses the current and zero freezes it. 
   Under water starts by itself when the camera dives into a Water Part or a terrain lake, and every solid surface gets the light pattern there, with or without ReceiveCaustics. Aqua turns it on everywhere, with the surface at WaterSurfaceY. UnderwaterColor and UnderwaterDensity set the water, UnderwaterSunbeams the strength of the beams. The beams are traced through the water: waves above focus the sunlight, so they stand in the refracted direction of the sun, move with the caustics on the ground and stop where something throws a shadow.
3. For soap bubbles choose SoapBubble and enable BubbleMotion. A block Part becomes a sphere. MeshParts keep their model. **Soap film & bubbles** controls the rainbow colors of the film (FilmStrength), a color over all of it (BubbleTint), how much it mirrors (BubbleRim), the sun on it (BubbleGlint), how far it floats up and down (BubbleDrift) and, for a glass-like look, how much it bends what is behind it (BubbleBend).

## Performance and limits

Water and bubbles reuse scene color and depth, copying only at active optical pass boundaries. Screen-space refraction can only sample visible geometry. Layers of transparent surfaces cannot all refract one another. The caustic projection uses a 512 × 512 seamless wave texture and approximates sunlight focused through shallow water. Clouds fill a layer in the sky and are really three-dimensional: the sun lights them, they shade each other and, with CloudGroundShadows, the land. They drift with WindDirection and CloudSpeed. CloudCoverage, CloudDensity, CloudSoftness, CloudScale and CloudAltitude shape them, CloudShadowStrength darkens their undersides and CloudSilverLining lights their edges against the sun.

The renderer considers up to 16 enabled local lights with positive brightness and range. Local shadows use intersections with up to 12 oriented opaque bounding boxes. Mesh silhouettes are approximate. The sun has two shadow maps, a sharp one up to 35 m and one up to ShadowDistance.

| Quality | Resolution | Sun shadows | Contact shadows | Nearby reflections | God rays, bloom | Grass (if on) and leaves | Smooth edges |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Potato | 50% | off | off | off | off | flat | off |
| Low | 70% | one map | off | off | off | flat | FXAA |
| Medium | 85% | two maps | on | on | on | real, 20 m | over several frames |
| High | 100% | two maps, softer with distance | on, with bounced light | on, finer | on | real, 32 m | over several frames |

Equal objects are drawn together, and nothing outside the view is drawn at all. Press **F3** in Studio for FPS, frame time, draw calls and the other numbers.

Configure CMake with `-DVELVET_LIGHTING_TESTS=ON`, build the LightingSmoke target and run `ctest --test-dir build -C Release -R LightingSmoke --output-on-failure` on an OpenGL 3.3 desktop. The test covers presets, invalid inputs, Luau transitions, scene serialization and all 64 preset, quality and framebuffer combinations.
