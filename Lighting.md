# Lighting Studio

Extract the complete Windows ZIP. Run **VelvetPlayer.exe** beside **game.manifest.json** for the animated pool. In **StudioVelvet.exe**, create a baseplate, open **View → Lighting** and select a look. You can also open Lighting Studio from the Lighting service in Explorer. Use the searchable Properties inspector to reset individual fields. Existing scenes retain saved values. Choose **Frutiger Aero** to apply all new defaults to an older scene.

New baseplates start with the FrutigerAero preset and a decorative showcase. The showcase folder contains a pool and bed, porcelain edges, six floating bubbles, a spotlight for Noir and a star emitter. The geometry has collision disabled. The showcase toggle removes the folder and its children, so move custom additions outside the folder first.

## Save, load and animate

**Save Preset** and **Load Preset** use a project-relative file such as `Lagoon.lighting.json`. A preset contains the Lighting service. Local lights, materials, models and emitters live in the scene. Selecting Aqua or Noir from the panel also adjusts the showcase baseplate or spotlight. Runtime preset changes affect only Lighting.

| Luau key | Look |
| --- | --- |
| FrutigerAero | 7000 K key light, cobalt and cyan sky, emerald and aqua bounce, tinted shadows |
| Aqua | Depth attenuation, caustics, underwater warping and shafts |
| Anime | Three shading bands, warm highlights and outlines |
| Cyber | Indigo sky, cyan rims and bloom |
| Sunset | Low warm sun and coral clouds |
| Noir | Low saturation, dark fog and vignette |
| Studio | Soft shadows against a neutral backdrop |
| Natural | Smooth daylight with ACES Filmic |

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

Apply accepts a built-in key or JSON. Omit seconds for an instant change. A new transition starts from the current frame, with eased numeric interpolation, spherical sun travel, shortest-path environment rotation and intensity fades. Discrete modes and texture paths switch halfway. A malformed value returns false and leaves the current look intact. A partial JSON object fills missing fields from FrutigerAero. Use lower camel case in files, for example `{"sunKelvin":7000,"exposure":1.1,"skyMidColor":[0.03,0.5,1]}`. Use PascalCase for Luau properties.

The C++ LightingConfig alias shares the ECS component. The fields in engine/ecs/Lighting.inc define property names, ranges, defaults, editor groups, scene IO and Luau bindings. The corresponding files for lights and materials are Light.inc and Surface.inc. The shared preset API is declared in engine/scene/SceneSerializer.hpp and implemented in LightingPresets.inl.

## Lighting and optics

- **Sky & Sun** controls the sun, atmospheric scattering and drifting cumulus. ClockTime and SunAzimuth recompute SunDirection. Set SunDirection directly for a custom vector. KelvinEnabled multiplies the chosen SunColor by a temperature tint. SunSize changes the visible disc. SunAngularRadius controls directional shadow softness. Use a project-relative equirectangular SkyboxTexture to replace the procedural sky. EnvironmentRotation rotates the sky and its reflections together.
- **Surface & Shadows** controls ambient bounce, sky reflections, contact occlusion, directional shadow filtering, rim and specular response. ShadingBlend runs from smooth at 0 to cel shading at 1. Environment reflections include the sky or panorama. Nearby geometry is not reflected.
- **Fog & God Rays** supports None, Linear, Exp, Exp2 and Height. HeightFogEnabled can add a separate layer. Shafts sample scene depth toward the projected sun at reduced resolution.
- **Color Grading & FX** includes Vibrant, Neutral, ACES Filmic, AgX, Reinhard and None. The three color wheels adjust shadows, midtones and highlights. White is neutral. Bloom, sparkles, lens flare and chromatic aberration have independent switches.
- Insert a PointLight, SpotLight, AreaLight or EmissiveLight from Explorer. Use Brightness, Color, Range and Falloff per light. SpotAngle and InnerAngle are full cone angles in degrees. Spots and rectangular area lights point along local negative Z. Width and Height set the rectangle. Width also controls the effective size of an emissive source. An emissive material glows independently of a local light.

## Materials, water and bubbles

Choose SurfaceType in **Properties → Surface** on a Part or MeshPart. Standard preserves mesh UVs by default. WorldUV uses the dominant world plane, UVScale adjusts repetition, MacroVariation blends detail, and NormalStrength controls procedural relief. Grass, Foliage and Sand reduce specular glare. Imported albedo textures use sRGB decoding, mipmaps and anisotropic filtering when available.

1. Place a GlossyWater part above an opaque bed. Start with Transparency at 0. The shader already supplies optical transmission. WaterIOR controls grazing reflections. Absorption and WaterDepthScale set the Beer–Lambert attenuation by channel. Refraction, WaveStrength, MicroRipples and FoamWidth control distortion and shoreline blending.
2. Enable ReceiveCaustics on the bed and submerged objects. Set CausticsMaxHeight just above the waterline. Disable reception on unrelated low surfaces because the height cutoff applies across the scene. Start with CausticsScale 1.4, CausticsSpeed 0.65 and CausticsIntensity 0.32. Negative speed reverses the current and zero freezes it. Underwater adds camera-wide absorption.
3. For soap bubbles choose GlassBubble, set Transparency to 0.63, Iridescence to 1, Reflectivity to 0.7 and enable BubbleMotion. A block Part becomes a sphere. MeshParts keep their model. **Soap film & bubbles** controls film, bend, rim, glint and drift.

## Performance and limits

Water and bubbles reuse scene color and depth, copying only at active optical pass boundaries. Screen-space refraction can only sample visible geometry. Layers of transparent surfaces cannot all refract one another. The caustic projection uses a 512 × 512 seamless wave texture and approximates sunlight focused through shallow water. Cloud shading uses a baked panoramic distribution of lobes with live procedural detail. These effects approximate light transport.

The renderer considers up to 16 enabled local lights with positive brightness and range. Local shadows use intersections with up to 12 oriented opaque bounding boxes. Mesh silhouettes are approximate. The sun uses a separate shadow map. Potato and Low skip shadows, SSAO, bloom, shafts and threshold sparkles. Medium adds a second caustic pattern and High adds color separation. Use Settings to reduce quality on slower GPUs.

Configure CMake with `-DVELVET_LIGHTING_TESTS=ON`, build the LightingSmoke target and run `ctest --test-dir build -C Release -R LightingSmoke --output-on-failure` on an OpenGL 3.3 desktop. The test covers presets, invalid inputs, Luau transitions, scene serialization and all 64 preset, quality and framebuffer combinations.
