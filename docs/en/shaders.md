# Shaders of a game

How a game writes its own shaders without repeating the engine's shadows, wind, fog and passes, in three levels: (1) **material shaders**, functions in plain HLSL that the engine builds into every pass and draw path; (2) the engine's **public HLSL library**; (3) **custom render passes** at fixed points of the frame. The engine's standard material and impostors use the same mechanism as a game's.

State (2026-11-04): **built**, terrain and water paths, impostors' custom values and values over a game's run (gap 32 of the port) included, and impostors lit as their meshes (gap 34). The author accepted the eight decisions at the end on 2026-11-03. The game's needs that shaped it are gap 31 of the theHunter Classic port (its `docs/ENGINE_GAPS.md`); nothing of that game's names or formats is in the engine. Examples: `examples/render/material_shader` (leaves lit through from behind), `examples/render/custom_pass` (a pulse of light from the scene's depth), `examples/world/ground_shader` (wet ground and muddy water).

## Terms

- **Material shader**: one `.material.hlsl` file of a game with up to four optional functions (`Vertex`, `Surface`, `Light`, `Ambient`), its own parameters and textures.
- **Draw path**: the way geometry reaches the card: `mesh` (`DrawMesh`, `DrawModel`), `skinned` (`DrawSkinnedMesh`), `instanced` (`DrawMeshInstances`, so also `Vegetation` and `GroundCover`), `impostor` (impostor cards of `Vegetation`, `DrawImpostorInstances`), `terrain` (`DrawTerrain`, so also `Terrain`), `water` (`DrawWater`).
- **Pass**: a stage of the frame that draws geometry: `shadow` (cascades and spot light shadows, depth only), `depth` (depth and motion vectors), `scene` (lit, with MSAA) or `scene_after_depth` (lit, depth tested first; used instead of `scene` when MSAA is off), `blend` (blended materials), `bake` (impostor pictures).
- **Variant**: one compiled shader for a draw path and a pass. **Pipeline**: an SDL GPU graphics pipeline made of a vertex and a fragment variant with the pass's fixed state.
- **Shader package** (`.pshader`, `poligon/render/shader_package.h`): the build's output for one material or pass shader: the contract version, what reflection found (parameters, draw data, textures, switches, paths) and every variant in DXIL and SPIR-V.

## Level 1: a material shader

```hlsl
// leaves.material.hlsl (examples/render/material_shader): leaves lit through from behind.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_LIGHT
#define MATERIAL_HAS_PARAMETERS
#define MATERIAL_HAS_CUSTOM

struct MaterialParameters {      // names, types and offsets from reflection
    float3 translucency_color;
    float sway;
};
static const MaterialParameters kMaterialDefaults = {float3(1.6, 1.7, 1.1), 0.05};
struct MaterialCustom {          // Surface -> Light
    float thickness;
};

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)
POLIGON_MATERIAL_TEXTURE(Texture2D<float>, thickness)

void Vertex(inout VertexState vertex, VertexContext context) {
    vertex.world_offset.y += sin(context.time + context.origin.x) * material.sway * context.wind.z;
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    float4 texel = base_color.Sample(base_color_sampler, input.uv0);
    surface.base_color = texel.rgb * input.color.rgb;
    surface.alpha = texel.a * input.color.a;
    surface.custom.thickness = thickness.Sample(thickness_sampler, input.uv0);
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    float3 lit = DefaultLight(surface, light, context);
    if (light.kind != LIGHT_KIND_SUN) {
        return lit;
    }
    float through = saturate(5.0 * dot(surface.normal, light.to_light) * dot(surface.normal, -context.to_camera) - 0.5);
    float3 shine = (1.0 - surface.custom.thickness) * light.color * material.translucency_color * light.shadow;
    return lerp(lit, shine * surface.base_color, through);   // replaces the sun's term
}
```

```cmake
poligon_add_material_shader(my_game NAME leaves SOURCE shaders/leaves.material.hlsl)   # -> bin/shaders/leaves.pshader
```

```cpp
poligon::ShaderPackage package;
poligon::LoadShaderPackage("shaders/leaves.pshader", package, error);
const poligon::MaterialShaderHandle leaves = renderer.CreateMaterialShader(package, error);   // all pipelines now
poligon::Material material;
material.SetShader(leaves);                          // the package's defaults
material.SetTexture("base_color", color);
material.SetParameter("sway", 0.03f, &error);        // false and a message for an unknown name or a wrong type
```

### The file

- Plain HLSL 2021 as DXC compiles it (rule 7: no language of our own). Order: switches (`#define`), the structs and defaults, `#include "poligon/material.hlsli"`, textures, functions.
- Switches: `MATERIAL_PATHS` (draw paths to compile for; `MATERIAL_PATH_MESH` by default); `MATERIAL_HAS_VERTEX`, `MATERIAL_HAS_SURFACE`, `MATERIAL_HAS_LIGHT`, `MATERIAL_HAS_AMBIENT` (functions it defines; the others are the engine's); `MATERIAL_HAS_PARAMETERS`, `MATERIAL_HAS_DRAW_DATA`, `MATERIAL_HAS_VARYINGS`, `MATERIAL_HAS_CUSTOM` (structs it defines: `MaterialParameters` with `kMaterialDefaults`, `MaterialDrawData` with `kDrawDataDefaults`, `MaterialVaryings`, `MaterialCustom`; the others are empty); `MATERIAL_BLEND` (always blended: `blend` pass only); `MATERIAL_BLEND_OPTIONAL` (solid, cut out or blended as the `Material` says when drawn; without it a `BlendMode::Blend` material of the shader is a fatal error where it is drawn, and `Renderer::FindMaterialProblem` says so before: a material file is then drawn solid, with a message); `MATERIAL_READS_SCENE` (blended and reads the scene behind it: `SceneColor(uv)`, `SceneDepth(pixel)`, `SceneSize()`); `MATERIAL_VERTEX_EXTRA` (reads the extra vertex stream); `MATERIAL_OWN_FOG` (the material applies fog itself); `MATERIAL_HAS_WATER` (defines `Water`, water path). The build reads the switches back from the compiler (a probe), not from the text.
- `MaterialParameters`: `float`, `int`, `uint` and their vectors, `float4x4`, arrays of them; at most 256 bytes after HLSL's packing. `material.NAME` reads one in any function.
- Textures: `POLIGON_MATERIAL_TEXTURE(TYPE, NAME)` declares `NAME` and `NAME_sampler`; `POLIGON_MATERIAL_VERTEX_TEXTURE` one the vertex stage reads. Types `Texture2D<T>`, `Texture2DArray<T>`, `TextureCube<T>`, `Texture3D<T>`. At most 8 fragment textures (7 with `MATERIAL_READS_SCENE`) and 4 vertex textures. All share the material sampler (repeat, anisotropic).
- Names the engine keeps: anything starting with `poligon_` or `Poligon`, and the frame's private names of `poligon_internal/frame_resources.hlsli` (`light_direction`, `shadow_texture`, `camera_position` and the rest), and on the terrain and water paths names starting with `terrain_` and `water_` (`poligon_internal/terrain_bindings.hlsli`, `water_bindings.hlsli`, `material_bindings.hlsli`). A material that declares one of them fails to compile with DXC's message about a redefinition.

### The functions

All four are optional; a material without any is the standard material with other textures.

- `void Vertex(inout VertexState vertex, VertexContext context)`: before the engine's transform, in every pass of the material's paths. `VertexState`: `object_position`, `object_normal`, `object_tangent` (sign in w; zero without the extra stream), `uv0`, `uv1`, `color`, `extra0`, `extra1`, `world_offset` (meters, added after the transform, wind and trampling), `varyings`. `VertexContext`: `time`, `wind` (as `ApplyWind` takes it), `wind_response` (the `Material`'s bend and flutter), `noise_shift`, `instance` (foot, brightness, fade, a random number), `axis_x`, `axis_y`, `axis_z`, `origin` (the transform, camera-relative), `draw`, `previous`.
- **Motion vectors**: the depth pass calls `Vertex` a second time with the previous frame's time, wind and draw data (`previous` true), so displaced geometry moves correctly under TAA. `Vertex` must depend on nothing but its arguments.
- **One shape in every pass**: shadows, depth, the scene, blending and impostor baking run the same `Vertex`; `POLIGON_BAKING` is defined in the bake variant.
- `MaterialSurface Surface(SurfaceInput input)`: `SurfaceInput` has `uv0` (times `uv_scale`), `uv1`, `color` (the material's color times the instance's brightness, times the extra stream's color), `world_normal`, `world_tangent`, `world_position` (camera-relative), `absolute_position` (world, in floats), `to_camera`, `pixel`, `is_front_face`, `time`, `instance`, `draw`, `varyings`. `MaterialSurface`: `base_color`, `alpha`, `normal`, `geometric_normal`, `metallic`, `roughness`, `occlusion`, `direct_occlusion`, `emission`, `translucent`, `normal_variance` (relief finer than a pixel, as a variance of slopes; the water path's hidden waves; 0 elsewhere), `custom`. `DefaultSurface` fills it from the vertex; `ApplyNormalMap` applies a normal map (tangents from the stream, or derived per pixel).
- After `Surface` the engine cuts out below the material's `alpha_cutoff` and by the level-of-detail fade, in every pass; in `shadow` and `depth` only the alpha is used and DXC removes the rest.
- `float3 Light(MaterialSurface surface, LightInput light, ShadingContext context)`: once for the sun and once for every point or spot light reaching the pixel. `LightInput`: `kind`, `to_light`, `color` (arriving, without shadow), `specular_color` (the same light as highlights get it: the sun's `DirectionalLight::specular_color` when it has one, otherwise `color`; contract 1.2), `shadow`, `distance`. Returns the light sent to the camera, so it replaces the default term. `DefaultLight`, `DefaultLightReflection`, `ThinLeafLight` are the engine's, callable in parts.
- `float3 Ambient(MaterialSurface surface, ShadingContext context)`: sky and ground light with the sky light map and the sky occlusion map; `DefaultAmbient` and `DefaultAmbientParts` are the engine's. `HemisphereAmbient(surface, context, sky_color, ground_color)` is ambient light from two colors the material gives (the sky's from above, the ground's from below, the sky's share cut by the sky occlusion map), whatever the sky model and the sky light map: with its colors as parameters that the game changes every frame (`Renderer::SetMaterialShaderParameter`) it gives terrain and grass the hemisphere of an older game (example `examples/render/sun_light`).
- Then the engine adds `emission`, distance fog and haze, unless `MATERIAL_OWN_FOG`.
- **Colors** are linear and wide-range. A game lighting in stored sRGB values reads its textures as data (`color 0` in the asset list) and converts with `SrgbToLinear` and `LinearToSrgb`.

### Terrain path

```hlsl
// wet_ground.material.hlsl (examples/world/ground_shader): ground darker and glossier where wet.
#define MATERIAL_PATHS MATERIAL_PATH_TERRAIN
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_PARAMETERS
struct MaterialParameters { float water_level; float wet_band; };
static const MaterialParameters kMaterialDefaults = {0.0, 0.6};
#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = TerrainSurface(input);   // the engine's ground
    float wet = 1.0 - saturate((input.absolute_position.y - material.water_level) / material.wet_band);
    surface.base_color *= lerp(1.0, 0.45, wet);
    surface.roughness = lerp(surface.roughness, 0.25, wet);
    return surface;
}
```

```cpp
terrain_config.material.shader_material.SetShader(wet_ground);   // TerrainMaterial::shader_material
terrain_config.material.shader_material.SetParameter("water_level", 0.0f);
```

- `TerrainMaterial::shader_material` is a `Material` holding the shader (built with `MATERIAL_PATH_TERRAIN`), its parameters, textures and draw data; of its other fields only `color` applies (`SurfaceInput::color`). Without a shader the engine's terrain shader draws (`shaders/materials/terrain.material.hlsl`, a package with no functions of its own: the terrain path draws `TerrainSurface` for a material without `Surface`).
- `TerrainSurface(input)` is the engine's ground (layers mixed by the weight images, height blending, the steep color, the ground's direction from the heights); `SampleTerrainLayers(input)` gives it in parts (`TerrainLayers`: `base_color`, `normal`, `ground_normal`, `roughness`, `steep`, `far`). Call them outside branches that differ from pixel to pixel (they take derivatives).
- On the terrain path `SurfaceInput::uv0` is the pixel's place on the height map in points, `world_normal` points up (the ground's direction comes from the heights), `instance` is empty. `Vertex` gets the ground's point in `object_position` (the terrain's object space is the world relative to the camera, skirts already pulled down) and may move it by `world_offset` in every pass, shadows and motion vectors included.
- Passes: shadow, depth (with motion vectors) and scene; the ground is solid (`MATERIAL_BLEND` is refused) and one-sided. `POLIGON_PATH_TERRAIN` is defined in its variants; elsewhere the terrain functions give a flat white ground, so one material may also have other paths (`TerrainSurface` on a mesh is plain white).
- Five textures of the material's own: the terrain's take slots 5 to 7, 14 and 15 (Bindings).

### Water path

```hlsl
// muddy_water.material.hlsl (examples/world/ground_shader): muddy water with foam at the shore.
#define MATERIAL_PATHS MATERIAL_PATH_WATER
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_WATER
#define MATERIAL_HAS_PARAMETERS
struct MaterialParameters { float3 mud; float foam_depth; };
static const MaterialParameters kMaterialDefaults = {float3(0.09, 0.07, 0.03), 0.25};
#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = WaterSurface(input);   // the waves
    surface.base_color = material.mud;               // the light the water scatters back
    return surface;
}

float3 Water(MaterialSurface surface, WaterInput water) {
    float3 color = DefaultWater(surface, water);
    float foam = saturate(1.0 - water.depth / material.foam_depth) * saturate(0.5 + 6.0 * (surface.normal.x + surface.normal.z));
    return lerp(color, WaterLightInWater(water) * 0.8, foam);
}
```

- `WaterMaterial::shader_material` likewise (`color` applies); without a shader the engine's water shader draws (`shaders/materials/water.material.hlsl`, no functions of its own).
- The water pass draws each surface over the finished single-sample scene, testing and writing depth: the mesh path's vertex shader (`Vertex` may move the surface: waves of real geometry), then `Surface` (by default `WaterSurface`: the waves in `normal`, waves smaller than a pixel in `normal_variance`, WaterMaterial's `color` in `base_color` and `roughness`), then `float3 Water(MaterialSurface surface, WaterInput water)` (`MATERIAL_HAS_WATER`; by default `DefaultWater`: refraction and reflection mixed by Fresnel's law, the sun's highlight, emission), then distance fog and haze (unless `MATERIAL_OWN_FOG`) and the fade into the ground at the shore, times the surface's `alpha`. `Light` and `Ambient` are not called on the water path.
- `WaterInput` (`MakeWaterInput`): `position`, `to_camera`, `uv`, `ground` (what the scene shows straight under the pixel), `depth` (meters of water), `distance`, `sun_visibility`. The steps are functions to call in parts: `WaterWaveSlope`, `WaterLightInWater`, `WaterRefraction`, `WaterReflection`, `WaterFresnel`, `WaterSunHighlight`, and `WaterSceneColor(uv)`, `WaterSceneDepth(uv)` for the scene under the water. `POLIGON_PATH_WATER` is defined in the water variant; elsewhere they give plain values.
- Six textures of the material's own: the water's take slots 6, 7, 14 and 15 (Bindings).

### Draw data and the extra vertex stream

- **Draw data**: `MaterialDrawData` (at most 512 bytes), values per draw rather than per material: `Material::SetDrawData` on the material passed to the draw. The depth pass gets the previous frame's draw data for a draw with an `object_id` (motion vectors); other draws use this frame's for both.
- **Extra vertex stream** (`MATERIAL_VERTEX_EXTRA`): `MeshVertexExtra`, 64 bytes a vertex (`color`, `tangent` with the sign in w, `data0`, `data1`), a second vertex buffer given to `CreateMesh` and `CreateSkinnedMesh`. Models get it from glTF `COLOR_0`, tangents, `TEXCOORD_2` and `TEXCOORD_3`; the cooker keeps it only for meshes whose material's shader reads it. A mesh without the stream drawn with such a material is refused with a message.

### Values over a game's run

```cpp
// Every material of the shader that did not set "occlusion_direct" itself, from the next EndFrame.
renderer.SetMaterialShaderParameter(foliage, "occlusion_direct", look.occlusion_direct);

// A kind of plant gives its materials values of its own (a model used as a tree and as a shrub).
poligon::PlantSettings shrub;
shrub.shader_parameters = {{"normal_up", {0.5f}}, {"translucency", {1.4f}}};
```

- A material holds the shader's defaults until it sets a parameter itself (`Material::SetParameter`, a `parameter` line of the asset list, `PlantSettings::shader_parameters`); `MaterialShaderValues::parameters_set` keeps a bit for every 4 bytes it set. The rest follow the shader's current values: `kMaterialDefaults` until `Renderer::SetMaterialShaderParameter(shader, name, value)` changes them, at any time, for every draw from the next `EndFrame` (terrain and water included). So a game's look file changes all leaves at once, and a value given per plant or per asset wins over it.
- `PlantSettings::shader_parameters` (name and components; an `int` or `uint` takes the numbers rounded) reaches every material of the kind whose shader has that name, and its impostor level; `MakePlantKind` stops the program for a name no material's shader has or values that do not fit. `PlantSettings::normal_up` and `occlusion_direct` apply to the standard material only.
- The cooked model keeps only the parameters the asset list names, so a model needs no recooking for a new value of the shader.

### Impostors

- A material with `MATERIAL_PATH_IMPOSTOR` and `MATERIAL_HAS_CUSTOM` keeps its `MaterialCustom` on impostors: the bake writes it into a third picture (`Impostor::custom`, RGBA8; BC3 when cooked) and the impostor gives it back to `Light`, blended between frames like the colors. So `MaterialCustom` then holds at most two floats (`float` or `float2` members), stored as 0 to 1; the tool packs and unpacks them (`PoligonPackCustom`, `PoligonUnpackCustom`, generated) and stops the build for anything else. The picture is read in the material's slot 7, so such a material has seven textures of its own.
- The asset cooker bakes such impostors with the list's shaders (`impostor bake`, [assets.md](assets.md)); `impostor_baker` bakes a model file's plain materials, without them.
- The third picture's other two values are the engine's. The third is the share of the pixel that parts of a material shader with `MaterialCustom` made at the bake: an impostor has one material and one `Light`, and the pixels of the plant's other materials (bark of the standard material) are lit by the engine's light (`DefaultLight`, `DefaultAmbient`), mixed by that share; the material's `Light` runs on its own parts only. (With two different shaders with `MaterialCustom` in one plant both count as its own and the impostor material's shader reads the other's values: a plant should have one.) The fourth is `translucent` as `Surface` gave it, so an impostor is translucent only where its mesh is.
- Impostors give `Light` the spread of the normals under the pixel in `normal_variance`: the baked normals of many leaves are blended (filtering, smaller copies, four frames) before `Light` runs, and their mean is shorter the more they differ (Toksvig: variance = (1 - length) / length; `ImpostorNormalLength(surface)` gives the length back, 1 = all agree). The normal handed over is the mean made unit long. A `Light` that is sharply non-linear in the normal (light through a leaf that grows quickly where the leaf stands between the camera and the sun) lights such a mean far more than it lights the leaves one by one; `normal * ImpostorNormalLength(surface)` brings it close. Measured (`impostor_light_test`, 600 leaves turned every way against the sun, as the mean over the leaves' pixels): mesh 0.64 to 0.70; impostor with the unit normal 0.76 to 0.84 at 150 m and 0.81 to 0.94 at 600 m; with the shortened normal 0.66 to 0.74 at 150 m and 0.68 to 0.81 at 600 m (+3 to 6 % and +6 to 16 %, Vulkan the higher, its filtering of the smaller copies differs). The engine's own light does not read it, so pictures of the standard material do not change.
- An impostor baked without the third picture (an older file, or a standard material) gives zeros, its own share 1 and translucent, as before. The impostor file (`poligon/render/impostor.h`, version 4) keeps it as `NAME_custom.png` (version 3, where all four values were the material's, is read with the last two as 1); `.pmodel` format 9 (cook version 10) keeps it after the other two pictures (format 8's third picture is left out when read: recook).
- Gap 34 (2026-11-04): `forest_scene` (medium and ultra, both backends, four views) is identical to the bit (its impostors have no third picture and the engine's light does not read the spread); every test picture too. Medium, measured in turns with the build before: 8.4 to 8.6, 8.5 to 8.6, 6.3 to 6.4, 8.8 ms against 8.4 to 8.7, 8.5, 6.3, 8.8.
- Memory: a third picture as large as the others, only for impostors of materials with custom values (in a cooked model one more BC3 picture: +50 % for such an impostor).
- Pictures of every test and of `forest_scene` (medium and ultra, both backends) are unchanged by these; medium, timed in turns against the build before them, 8.5 to 8.6, 8.5 to 8.6, 6.3 to 6.4, 8.8 ms against 8.6 to 8.7, 8.5 to 8.6, 6.3 to 6.4, 8.7 to 8.8.

### Variants and pipelines

| Draw path | Vertex variants | Fragment variants (opaque) | Fragment variants (blended) |
|---|---|---|---|
| mesh, skinned, instanced | one per path | `shadow`, `depth`, `scene` or `scene_after_depth` | `blend` |
| impostor | the engine's card | `impostor` or `impostor_after_depth` (the material's `Light` on the baked pictures) | none |
| bake (with `impostor`) | the mesh one | `bake` | none |
| terrain | the terrain's (heights from the height image, skirts) | `shadow_terrain`, `depth_terrain`, `scene_terrain` or `scene_after_depth_terrain` | none |
| water | the mesh one | `water` (the water pass) | none |

- Only what the renderer can use is made: `scene` with MSAA, `scene_after_depth` without. Both cull modes are made (a `Material` is one- or two-sided when drawn); shadows are drawn without culling.
- **Pipelines are made by `Renderer::CreateMaterialShader`**, on the main thread, never at a first draw; `GetMaterialShaderInfo` gives their number and time. Measured: the test material (4 paths) 22 pipelines in about 33 ms on Direct3D 12 and 2.6 ms on Vulkan; the leaves of the example 13.

## Bindings

SDL GPU gives a stage 16 textures with samplers, 8 storage textures, 8 storage buffers and 4 uniform buffers (`SDL_sysgpu.h`, release 3.4, checked on 2026-11-03).

Fragment shader of a lit variant:

| Slots | What |
|---|---|
| textures 0 to 7 | the material's, in declaration order; with `MATERIAL_READS_SCENE` slot 7 is the scene behind the surface |
| textures 8 to 13 | the frame's: sun shadow cascades, spot shadows, sky light map, cloud shadow, sky occlusion, ambient occlusion |
| textures 14 and 15 | the pass's: `blend` the volumetric fog image and the scene depth; impostors their pictures |
| storage buffer (t16) | point and spot lights and their tiles |
| uniform buffers 0 to 3 | frame, material (engine part, then `MaterialParameters`), draw (engine part, then `MaterialDrawData`), lights |

- Ambient occlusion was to move to a storage texture to free an eighth slot for `MATERIAL_READS_SCENE` (decision 4). SDL GPU refuses a texture both sampled and read as storage (an assertion in `SDL_CreateGPUTexture`), and the engine's other shaders sample it, so it stays sampled and such a material has 7 textures.
- The terrain path: the terrain's textures in slots 5 to 7 (heights, layer colors, layer normal maps) and 14, 15 (the two weight images), its layers' storage buffer after the lights' (t17), its values a block of the draw's uniform buffer before `MaterialDrawData`; its vertex shader the heights in slot 5 and the patches after them. The water path: the water's in slots 6, 7 (the brightness exposure adapted to, the sky mirror map) and 14, 15 (copies of the scene's color and depth), its values likewise in the draw's uniform buffer.
- Vertex shader: textures 0 to 3 the material's vertex textures, 4 the trample map; storage buffer the instance or joint matrices; uniform buffers frame, object, material, draw data (this frame's and the previous).
- SDL copies the whole texture table on every material change; the 16-slot tables cost 16 views where the old ones cost 11. With our SDL patches ([rendering.md](rendering.md), Backend) a heap change is correct, only slower; `descriptor_heap_test` and `many_materials_test` pass with this layout.

## Level 2: the HLSL library

Installed with the engine (`include/poligon/shaders/poligon/*.hlsli`, on the include path of both CMake functions), versioned with the contract. Functions take values; bindings and buffer layouts stay private (`engine/src/render/shaders/internal`).

| Header | What |
|---|---|
| `poligon/material.hlsli` | the material contract: structs, `POLIGON_MATERIAL_TEXTURE`, `DefaultSurface`, `ApplyNormalMap` |
| `poligon/pass.hlsli` | the render pass contract (Level 3) |
| `poligon/surface.hlsli` | `MaterialSurface`, `LightInput`, `ShadingContext`, `SunLight`, `LocalLightInput`, `DefaultLight`, `DefaultLightReflection`, `ThinLeafLight`, `DefaultAmbient`, `DefaultAmbientParts`, `HemisphereAmbient` |
| `poligon/frame.hlsli` | camera position and direction, sun direction, color and highlight color (`FrameSunSpecularColor`) |
| `poligon/brdf.hlsli` | GGX reflection (`SurfaceReflection`, `SurfaceReflectionTwoColors` for a light whose highlight has its own color, `SurfaceReflectionTerms`), `EnvironmentBrdf` |
| `poligon/shadows.hlsli` | `SunVisibility`, `SpotShadow`, `CloudShadow` |
| `poligon/sky_light.hlsli`, `poligon/sky.hlsli` | `SkyIrradiance`, `SkyRadiance`, `SkyVisibility`, `HorizonSky`, `SkyColor` |
| `poligon/lights.hlsli` | point and spot lights of the frame |
| `poligon/fog.hlsli` | `ApplyDistanceFog`, `ApplyAerialPerspective` |
| `poligon/wind.hlsli` | `ApplyWind`, `WindNoise` |
| `poligon/terrain.hlsli` | `TerrainLayers`, `SampleTerrainLayers`, `TerrainSurface` (the terrain path) |
| `poligon/water.hlsli` | `WaterInput`, `MakeWaterInput`, `WaterSurface`, `WaterWaveSlope`, `WaterLightInWater`, `WaterRefraction`, `WaterReflection`, `WaterFresnel`, `WaterSunHighlight`, `DefaultWater`, `WaterSceneColor`, `WaterSceneDepth` (the water path) |
| `poligon/normals.hlsli`, `poligon/depth.hlsli`, `poligon/color.hlsli`, `poligon/noise.hlsli`, `poligon/geometry.hlsli` | normal maps, depth to distance and position, sRGB and luminance, `InterleavedGradientNoise`, `KeptByFade`, cube faces |

The engine's own shaders include the same headers (`shaders/common/*.hlsli` now include the library), so a fix there reaches every shader.

## Level 3: custom render passes

```hlsl
// pulse.pass.hlsl (examples/render/custom_pass)
#define PASS_HAS_PARAMETERS
struct PassParameters { float3 center; float radius; };
static const PassParameters kPassDefaults = {float3(0.0, 0.0, 0.0), 10.0};
#include "poligon/pass.hlsli"
POLIGON_PASS_TEXTURE(Texture2D<float>, scene_depth)
struct PassOutput { float4 light : SV_Target0; };
PassOutput Pass(PassInput input) {
    float depth = scene_depth.Load(int3(int2(input.position.xy), 0));
    float3 place = WorldPositionFromDepth(input.uv, depth, PassInverseViewProjection());
    float ring = saturate(1.0 - abs(length(place.xz - pass_parameters.center.xz) - pass_parameters.radius));
    PassOutput output;
    output.light = float4(ring * float3(0.2, 2.0, 3.0), 1.0);
    return output;
}
```

```cpp
// poligon_add_render_pass_shader(my_game NAME pulse SOURCE shaders/pulse.pass.hlsl)
poligon::RenderPassDesc desc;
desc.point = poligon::RenderPassPoint::AfterWater;
desc.shader = &package;                                       // LoadShaderPackage("shaders/pulse.pshader", ...)
desc.outputs = {{"scene", poligon::RenderPassBlend::Add}};
const poligon::RenderPassHandle pulse = renderer.CreateRenderPass(desc, error);   // pipeline made here
// each frame, between BeginFrame and EndFrame:
poligon::RenderPassCall call(pulse);
call.SetParameter("radius", 12.0f);
renderer.DrawRenderPass(call);
```

- **Kinds** (`PASS_KIND`): `PASS_KIND_FULLSCREEN` (the default; `PassOutput Pass(PassInput input)` per pixel), `PASS_KIND_MESH` (`PassVaryings PassVertex(PassVertexInput input)` then `PassOutput Pass(PassVaryings input)`, for `RenderPassCall::mesh` with `transforms` relative to `origin`; `PASS_WRITES_DEPTH` writes the scene's depth, only at `AfterOpaque`; `RenderPassDesc::double_sided`), `PASS_KIND_COMPUTE` (`void PassCompute(uint3 id)` in groups of `PASS_THREADS_X/Y/Z`, 8 x 8 x 1 by default; it writes the pass's targets declared with `POLIGON_PASS_STORAGE_TEXTURE`; `RenderPassCall::groups`, or by default enough to cover its first storage texture).
- **Outputs**: `PassOutput` is the shader's own struct of `SV_Target0` to `SV_Target3`; `RenderPassDesc::outputs` names, for each, `"scene"` or one of the pass's targets and a blend (`Replace`, `Add`, `Alpha`). Outputs of one pass have one size.
- **Targets** (`RenderPassDesc::targets`): images of the pass's own, `name`, `format` (`Rgba8`, `Rgba16Float`, `Rg16Float`, `R16Float`, `R32Float`), `scale` of the point's size, `history` (two images swapped every frame; the previous frame's is read as `NAME_history`, zero on the first frame, after a resize and after a camera cut; `PassHasHistory()` says which), `clear` (cleared every frame before the first write). Made per view: the window and each render target have their own, so histories are per camera. `GetRenderPassTexture(pass, name, view)` gives a target as a texture for materials and other passes.
- **Textures by name**: `scene_color` (the scene at the point; a copy when the pass also writes the scene), `scene_depth` (reversed: 1 near, 0 the sky; at the points after TAA still the drawn size), `motion` (TAA's motion vectors; zero without TAA), `ambient_occlusion` (white when off), and from `BeforeToneMapping` on (a pass at an earlier point that reads them is refused) `bloom` (the scene blurred over many sizes, the engine's bloom image at half size before it is added; made whenever a pass reads it, also with `PostSettings::bloom` off or `bloom_strength` 0, when none of it is added to the picture) and `exposure` (one pixel: the multiplier tone mapping applies this frame, `PostSettings::exposure` times automatic exposure's, written once a frame before the first pass that reads it); a target's name; `NAME_history`; anything else is set on the call (`RenderPassCall::SetTexture`; a draw without it stops with a message). At most 16 sampled and 8 storage textures. Samplers: linear clamp; point for `scene_depth` and `motion`.
- **The frame**, through functions of `pass.hlsli`: `PassViewProjection` (jittered before TAA), `PassInverseViewProjection`, `PassUnjitteredViewProjection`, `PassPreviousViewProjection`, `PassProjectionInfo`, `PassCameraPosition`, `PassTime`, `PassSize`, `PassSceneSize`, `PassOutputSize`, `PassJitter`, `PassTemporalAa`, `PassFrameIndex`, `PassHasHistory`, `PassSunDirection`, `PassSunColor`. Positions are camera-relative, as the renderer draws. `pass_parameters.NAME` reads a parameter (`PassParameters`, at most 1024 bytes).
- `DrawRenderPass` queues a run for this frame; the runs of one point go in the order of the calls. Pipelines are made by `CreateRenderPass`; images when a pass first runs in a view.

| Point | Where | Size |
|---|---|---|
| `AfterOpaque` | after the scene, ground strips and decals, before water | drawn (`render_scale`), jittered |
| `AfterWater` | after water, before clouds and fog | drawn, jittered |
| `BeforeBlend` | after clouds and fog, before blended materials | drawn, jittered |
| `AfterBlend` | after blended materials, before TAA | drawn, jittered |
| `BeforeToneMapping` | after TAA, particles and bloom | output with TAA, drawn without |
| `AfterToneMapping` | after tone mapping and grading, before the 2D overlay | output |
| `AfterOverlay` | after the 2D overlay, before the debug windows | output |

- Before TAA a pass draws with the jittered camera, so TAA smooths it with the scene. After tone mapping the scene is the displayable sRGB image (the shader reads and writes linear values; the card converts).
- A pass that tests or reads the scene's depth makes the depth pass run in frames that would otherwise skip it.
- **A game's final grade of the picture** (gap 39 of the port): a full-screen pass at `BeforeToneMapping` writing `"scene"` with `Replace` reads `scene_color` (linear, before exposure and the tone curve), `bloom` and `exposure`, and does what an older game's last shader did (blur towards the edges, glow or local contrast against the blurred image, saturation by brightness, a tint); the engine then applies the exposure, the tone curve, grading and the color table. A pass at `AfterToneMapping` gets the same names on the displayable image. A separate kind of final shader was the other way considered and not taken (the author's decision of 2026-11-14): it would do what such a pass does. Example `examples/render/final_pass`, test `final_pass_test`. Cost: nothing unless a pass reads them; `bloom` costs the bloom chain where bloom is otherwise off (nothing more where it is on), `exposure` one pixel.
- Not given to passes (yet): the shadow images, cloud shadow, sky occlusion, the sky light map and the fog image. A pass needing them is a material, or waits for a point that hands them over.

## Asset list and textures

```
shader leaves
source shaders/leaves.pshader            # the built package, relative to the source folder

model trees/aspen
source veg/aspen.gltf
material Leaves                           # a material of the model by name, * for all
material_shader leaves
parameter translucency_color 1.6 1.7 1.1
material_texture thickness from normal channels a format bc4 color 0
material_texture crown_occlusion file veg/aspen_crown.png
```

- A `shader` asset is cooked as is (`NAME.pshader`); `AssetLibrary::LoadMaterialShader` loads it once and makes its pipelines; models whose materials name a shader load it before they are uploaded.
- A `material` block: `material_shader NAME`, `parameter NAME VALUES` (checked against the package: an unknown name, a wrong count or a value of the wrong type is an error naming the line), `material_texture NAME from SLOT` (`base_color`, `normal`, `orm`, `emissive`, `occlusion`: the material's own image in the model file) or `file PATH`, with `channels`, `format`, `color`. Shader textures named like the material's own images get those images without a line.
- **Channels** (texture assets and material textures): `channels` picks for the output a source channel per position (`r g b a`, `0`, `1`; one letter makes a one-channel texture); `format` `bc1`, `bc3`, `bc4`, `bc5`, `rgba8` (by default from the channels: one BC4, two BC5); `color 0|1`. So a normal map's alpha, lost in BC5, becomes `material_texture thickness from normal channels a`. Each result is cooked and shared like any other texture.
- `.pmodel` format 7 (cook version 8): materials keep their shader's name, parameters and textures; meshes their extra stream when it is read. Format 8 (cook version 9) adds the impostor's third picture; format 9 (cook version 10) gives its last two values to the engine.
- BC7 would need a new library (stb_dxt has no BC7); not planned.

## Build

- Shaders are compiled **only when the game is built**: DXC to DXIL and SPIR-V. No compiler at run time; nothing of DXC ships with a game.
- `poligon_shader_tool` (`tools/shader_tool`), built with the engine:
  1. a **reflection** compile of the shader to SPIR-V with every binding kept: the parameters' and draw data's members with types and offsets, the textures in declaration order (`__COUNTER__` bindings in sets the reflection mode of the macros uses);
  2. a **probe** compute shader that stores the switches and the defaults into a buffer; DXC folds them into constants read back from the SPIR-V. DXC drops initializers of constant buffer members without a word, hence the probe;
  3. every variant (a material) or stage (a pass), each to DXIL and SPIR-V, from an entry file the tool writes (slot numbers, `#include` of the game's file, the engine's main in `engine/src/render/shaders/internal`);
  4. a check of every binding against what the engine tells SDL (a material reaching a resource its pass lacks, such as a light in the shadow pass, is an error naming the variant), then the `.pshader` and a dependency file, so changing any included file rebuilds it.
- `poligon_add_material_shader(TARGET NAME n SOURCE f [OUTPUT_DIRECTORY d])` and `poligon_add_render_pass_shader(...)` (`cmake/PoligonShaders.cmake`) build `d/n.pshader` (default `bin/shaders`) before TARGET.
- **Errors**: DXC's messages name the game's file and line. An error placed in the engine's files (a function with the wrong signature) gets a line saying the material does not match the contract, before DXC's note that names the game's line. `shader_tool_reports_body`, `shader_tool_reports_signature` and `shader_tool_reports_pass` check the place.
- The engine's standard material is a package built by the same tool and embedded in the library.
- `--dxc DIR` tells the tool where DXC's `dxcompiler.dll` is (default: the tool's folder, where the engine's build copies it). DXC from 1.8.2505 signs DXIL itself (Microsoft opened the validator hash in 2024), so Microsoft's `dxil.dll` is not used; the tool loads it only if it lies next to an older `dxcompiler.dll`, and refuses DXIL that comes out unsigned (Direct3D 12 would refuse it outside developer mode).
- **poligon-dev** holds the tool with DXC's `dxcompiler.dll` next to it (LLVM's license, `licenses/directx-dxc.txt`; no `dxil.dll`, decision 8 below), the library, the private entry files (`shaders/internal`) and both CMake functions. `POLIGON_DXC_DIR`, when set, names a folder with another `dxcompiler.dll`.
- **Live reload** comes later and is not blocked: rebuild the package, load it and remake its pipelines between frames.

## Contract version

`POLIGON_SHADER_CONTRACT_VERSION_MAJOR` and `_MINOR` (1.2) are in `poligon/material.hlsli`, `poligon/pass.hlsli` and every package. A package of another major version is refused at load with both versions in the message; a minor version only adds. Stable: the function names and signatures, the structs' fields, the switches, the texture macros, the limits, the draw paths and the pass points. Not stable: slot numbers, buffer layouts, the order of the frame's passes other than the points. 1.1 (2026-11-03) added the terrain and water paths, `MATERIAL_HAS_WATER` with `Water`, `MaterialSurface::normal_variance`, `poligon/terrain.hlsli` and `poligon/water.hlsli`; packages of 1.0 load unchanged. 1.2 (2026-11-06, gap 38 of the port) added `LightInput::specular_color`, `HemisphereAmbient`, `SurfaceReflectionTwoColors`, `SurfaceReflectionTerms` and `FrameSunSpecularColor`; packages of 1.1 load unchanged, but their compiled `DefaultLight` gives the highlight the sun's `color`, so a game rebuilds its packages to get `specular_color`.

## Built-in materials on the same mechanism

The standard material (PBR, cut-out, blended, `normal_up`, `occlusion_direct`, occlusion map on `uv1`, emission, thin leaves) is `engine/src/render/shaders/materials/standard.material.hlsl`, a package built by the tool and embedded; impostor drawing and baking run through the material's variants. Pictures: 7 image tests differ from before in a single pixel by 1/255 and `forest_scene` in at most 0.06 % of pixels by at most 3/255, from the same arithmetic in another order (functions of the library in place of inlined code); every other test is identical to the bit.

The terrain (`terrain.material.hlsl`) and the water (`water.material.hlsl`) are packages on the same contract without functions of their own (the terrain path draws `TerrainSurface`, the water path `WaterSurface` and `DefaultWater`); their old shaders are gone. Pictures: of the 158 test pictures 156 are identical to the bit, `example_terrain_generator` differs in 2 pixels by 1/255 (and one is a damaged file on purpose); `forest_scene` (medium and ultra, both backends, four views) in 0.0004 to 0.005 % of pixels by at most 2/255, ground under the sun: the library's lighting in another order, as above. Medium in the four views 8.3, 8.3 to 8.4, 6.1 to 6.2, 8.6 to 8.7 ms against 8.2 to 8.4, 8.3, 6.1 to 6.2, 8.6 before. Found on the way: until 2026-11-03 the tool left the variants' own defines out, so `POLIGON_BAKING` was never defined in the bake variant (impostors baked with the standard material got `normal_up` and back faces keeping their normal as in the scene); now it is. Then, by the author's decision of 2026-11-03, the water's distance fog takes the sky's color (`Environment::fog_sky_color`) as on every other surface, where it used to keep the fog's own color: it matters only where distance fog is on, without volumetric fog (`forest_scene` in low: far water now fades into the haze with the far shore; medium and ultra, and every test picture, unchanged).

## What is not done

- **Previous draw data** only for draws with an `object_id`.
- **Two renderers at once** in one process are not supported (closing one shuts SDL's video down; tests make them one after another).

## Limits

| What | Limit | Why |
|---|---|---|
| material textures | 8, or 7 with `MATERIAL_READS_SCENE` | 16 SDL slots minus the frame's and the pass's |
| material textures on the terrain path | 5 | the terrain's take three of the material's slots |
| material textures on the water path | 6 | the water's take two of the material's slots |
| material textures with `MATERIAL_HAS_CUSTOM` and the impostor path | 7 | the impostor's custom picture takes slot 7 |
| `MaterialCustom` on the impostor path | 2 floats, 0 to 1 | one RGBA8 picture, whose other two values are the engine's |
| material vertex textures | 4 | the trample map takes the fifth slot |
| parameters | 256 bytes | one row of the material's uniform buffer per draw stays small |
| draw data | 512 bytes | 10 cylinders and a patch are 192 |
| extra vertex stream | 64 bytes a vertex | color, tangent, 8 floats |
| pass textures | 16 sampled, 8 storage | SDL's per-stage limits |
| pass outputs | 4 | |
| pass parameters | 1024 bytes | |
| pass points | 7 | the table above |

## Tests and examples

On both backends, with the debug layer: `final_pass_test` (a pass at `BeforeToneMapping` showing `scene_color`, `bloom` and `exposure` and grading the picture: `bloom` made with `bloom_strength` 0 and not added, the grade within 3/255 of the same formula on the processor, `exposure` by hand and automatic, a pass reading `bloom` before that point refused), `sun_light_test` (a material whose `Ambient` is `HemisphereAmbient` under the atmosphere model's sky: the bottom of a sphere has the lower color, and a new color set with `SetMaterialShaderParameter` in the next frame; the sun's `specular_color` in its highlight), `impostor_light_test` (a crown of leaves with a light through them and a trunk of the standard material, mesh against impostor at 150 and 600 m: the spread of the normals brings the impostor close, the trunk is lit by the engine's light, the impostor is not translucent where the mesh is not, the debug views `LightSpread` and `LightCustom`), `material_values_test` (the shader's own values reach the materials that did not set them and only those, wrong names and types refused; a kind of plant's parameters, an `int` rounded, winning over the shader's; the custom value baked into a third picture, kept by the impostor file, and the impostor lit by `Light` as the mesh is), `material_shader_test` (parameters and textures by name, draw data, `Surface` emission, `Light` replacing the default, `Vertex` in the picture, shadows and motion vectors, the mesh, instanced, skinned and impostor paths with an impostor baked by the shader, blending, the extra stream, wrong names and types), `material_paths_test` (`Vegetation` levels, a shader-baked impostor, `GroundCover`), `material_assets_test` (the asset list, a normal map's alpha as BC4, the extra stream from `COLOR_0`, mistakes with their line), `render_pass_test` (a pass at each of the seven points, reading the scene while writing it, a target with history and its reset on a camera cut, a compute pass whose target another pass shows through `GetRenderPassTexture`, a mesh pass writing depth hidden by the scene in front, a pass in a render target's view, a pass under TAA, mistakes in the description), `material_terrain_water_test` (a ground shader tinting the terrain by a parameter, darkening it by a texture of its own laid over the height map and lifting it by `Vertex` over a box, with and without MSAA, and on the mesh path; a water shader whose `Water` calling `DefaultWater` looks as the engine's water, whose `Water` replaces the light and whose `alpha` lets the floor show), the `shader_tool_reports_*` tests (`shader_tool_reports_terrain_textures`: six textures on the terrain path), and the examples `material_shader`, `custom_pass`, `ground_shader`, `sun_light` and `final_pass`. `tools\package_dev.ps1` builds `example_game` from poligon-dev with one material shader and one render pass in every configuration.

## Decisions

Accepted by the author on 2026-11-03; each is marked in the text above.

1. Textures declared by one macro, `POLIGON_MATERIAL_TEXTURE(TYPE, NAME)`, because SPIR-V for SDL needs each texture paired with its sampler at one binding and DXC cannot pair them without attributes.
2. Parameters' defaults in `static const MaterialParameters kMaterialDefaults`, read by a probe compile.
3. Our own build tool on DXC's reflection; SDL_shadercross is not used (its reflection gives counts only, no names or offsets; it would add a library and give less than DXC already gives).
4. 8 material textures; ambient occlusion as a storage texture. (Not possible in SDL GPU, see Bindings: 7 textures for `MATERIAL_READS_SCENE`.)
5. Terrain and water on the same mechanism (draw paths `terrain` and `water`). (Done on 2026-11-03: Terrain path, Water path.)
6. The material's `Light` on impostors, with up to four custom values in a third picture. (Done on 2026-11-04: Impostors; on 2026-11-04, gap 34 of the port, two of them became the engine's.)
7. An extra vertex stream of fixed layout (64 bytes) instead of attributes the material defines freely.
8. DXC with `dxil.dll` in `poligon-dev`, after reading its license. Read on 2026-11-03 (`LICENSE-MS.txt` of the DXC release vcpkg uses): the release's binaries are under Microsoft's DirectX Shader Compiler license, which lets one distribute only the code a "distributables file list in the software" names (the release has no such list) and only inside an application that adds significant function, binding everyone who receives it to terms protecting Microsoft and indemnifying Microsoft. Not on the license list of rule 2 and not clearly allowed. That license covers only `dxil.dll`, the signing library: `dxcompiler.dll` is under LLVM's license (NCSA). Since DXC 1.8.2505 the compiler signs with the open validator hash and never looks for `dxil.dll` (DXC's release notes; Godot 4.3 dropped `dxil.dll` the same way); checked on vcpkg's DXC of 2026-05-27, whose output with and without `dxil.dll` is identical to the byte. Decided by the author on 2026-11-03: **poligon-dev carries `dxcompiler.dll` and not `dxil.dll`**. A released game carries neither, its shaders being built with it.
