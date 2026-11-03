# Shaders of a game

How a game writes its own shaders without repeating the engine's shadows, wind, fog and passes, in three levels: (1) **material shaders**, functions in plain HLSL that the engine builds into every pass and draw path; (2) the engine's **public HLSL library**; (3) **custom render passes** at fixed points of the frame. The engine's own materials (standard PBR, leaves, grass, impostors, terrain, water) use the same mechanism as a game's.

State (2026-11-03): **designed; being built.** The author accepted the eight decisions at the end on 2026-11-03. The game's needs that shaped it are gap 31 of the theHunter Classic port (its `docs/ENGINE_GAPS.md`); nothing of that game's names or formats is in the engine.

## Terms

- **Material shader**: one `.material.hlsl` file of a game with up to four optional functions (`Vertex`, `Surface`, `Light`, `Ambient`), its own parameters and textures.
- **Draw path**: the way geometry reaches the card: `mesh` (`DrawMesh`, `DrawModel`), `skinned` (`DrawSkinnedMesh`), `instanced` (`DrawMeshInstances`, so also `Vegetation` and `GroundCover`), `impostor` (impostor cards of `Vegetation`), `terrain` (`DrawTerrain`), `water` (`DrawWater`).
- **Pass**: a stage of the frame that draws geometry: `shadow` (cascades and spot light shadows, depth only), `depth` (depth and motion vectors, for ambient occlusion and TAA), `scene` (lit, with MSAA) or `scene_after_depth` (lit, depth tested first; used instead of `scene` when MSAA is off), `blend` (blended materials), `bake` (impostor pictures).
- **Variant**: one compiled shader for a draw path and a pass. **Pipeline**: an SDL GPU graphics pipeline made of a vertex and a fragment variant with the pass's fixed state.
- **Shader package** (`.pshader`): the build's output for one material or pass shader: the contract version, what the compiler's reflection found (parameters, textures, functions, paths) and every variant in DXIL and SPIR-V.

## Level 1: a material shader

```hlsl
// leaves.material.hlsl: a leaf lit through from behind, with a thickness mask.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_LIGHT

// Parameters: names, types and offsets come from the compiler's reflection; defaults from kMaterialDefaults.
struct MaterialParameters {
    float3 translucency_color;
    float gloss_strength;
};
static const MaterialParameters kMaterialDefaults = {float3(2.9, 3.0, 1.9), 0.1};

struct MaterialVaryings {   // Vertex -> Surface (interpolated); empty when not needed
    float sway;
};
struct MaterialCustom {     // Surface -> Light; empty when not needed
    float thickness;
};

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, normal)
POLIGON_MATERIAL_TEXTURE(Texture2D<float>, thickness)

void Vertex(inout VertexState vertex, VertexContext context) {
    vertex.world_offset += WindSway(vertex.object_position, context);   // the game's own formula
    vertex.varyings.sway = length(vertex.world_offset);
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    float4 texel = base_color.Sample(base_color_sampler, input.uv0);
    surface.base_color = texel.rgb * input.color.rgb;
    surface.alpha = texel.a;
    surface.normal = ApplyNormalMap(input, normal.Sample(normal_sampler, input.uv0).xy);
    surface.custom.thickness = thickness.Sample(thickness_sampler, input.uv0);
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    float3 lit = DefaultLight(surface, light, context);
    if (light.kind != LIGHT_KIND_SUN) {
        return lit;
    }
    float through = saturate(dot(surface.normal, light.to_light) * dot(surface.normal, -context.to_camera) * 5.0 - 0.5);
    float3 shine = (1.0 - surface.custom.thickness) * light.color * material.translucency_color * light.shadow;
    return lerp(lit, shine * surface.base_color, through);   // replaces the sun's term, not added to it
}
```

```cmake
poligon_add_material_shader(my_game NAME leaves SOURCE shaders/leaves.material.hlsl)
```

```
model trees/aspen
source veg/aspen.gltf
material Leaves
shader leaves
texture thickness from normal channels a format bc4 color 0
parameter translucency_color 2.9 3.0 1.9
```

```cpp
const poligon::MaterialShaderHandle leaves = library.LoadMaterialShader(renderer, "leaves", error);
poligon::Material material;
material.shader = leaves;
material.SetTexture("base_color", color);
material.SetParameter("gloss_strength", 0.2f);   // false and a message for an unknown name or a wrong type
```

### The file

- Plain HLSL 2021 as DXC compiles it (rule 7: no language of our own). The order is fixed: switches (`#define`), the three structs and `kMaterialDefaults`, `#include "poligon/material.hlsli"`, textures, functions.
- Switches: `MATERIAL_PATHS` (which draw paths the material is used on; only their variants are compiled), `MATERIAL_HAS_VERTEX`, `MATERIAL_HAS_LIGHT`, `MATERIAL_HAS_AMBIENT` (the functions it defines; the others are the engine's defaults), `MATERIAL_BLEND` (blended: compiled for the `blend` pass only), `MATERIAL_READS_SCENE` (blended and reads the scene's color and depth behind it: refraction, glass, running water), `MATERIAL_VERTEX_EXTRA` (reads the extra vertex stream, see below). The build reads the switches back from the compiler (a probe, see Build), not from the text.
- `MaterialParameters` holds the material's own values: `float`, `int`, `uint`, `bool` and their vectors, `float4x4`; at most 256 bytes (16 rows of four floats) after HLSL's packing. Reflection gives each member's name, type and offset; `kMaterialDefaults` gives the defaults. A material without parameters leaves the struct empty.
- Textures are declared by `POLIGON_MATERIAL_TEXTURE(TYPE, NAME)`, one line each, which declares `NAME` and `NAME_sampler` (as Unity's `TEXTURE2D` and `SAMPLER` do). Types: `Texture2D<T>`, `Texture2DArray<T>`, `TextureCube<T>`, `Texture3D<T>` with `T` a float type. At most **8** per material (see Bindings). The macro only places the declaration in the slots the build assigned; the names are found by reflection.
- `material.NAME` reads a parameter in any function.

### The functions

All four are optional; a material without any is the standard material with other textures.

- `void Vertex(inout VertexState vertex, VertexContext context)`. Runs before the engine's transform, in every pass of the draw paths the material declares. `VertexState`: `object_position`, `object_normal`, `object_tangent` (with the sign in w; zero without the extra stream), `uv0`, `uv1`, `color`, `extra` (the extra stream), `world_offset` (meters, added after the transform, wind and trampling) and `varyings`. `VertexContext`: `time`, `wind` (direction, strength, gusts at the plant's foot as the engine computes them), `instance` (the transform's columns, the foot, brightness, fade, a random number from the foot), `draw` (the draw's own data, below), `camera_position`, `previous` (true while the engine works out the previous frame's position).
- **Motion vectors**: in the `depth` pass the engine calls `Vertex` a second time with the previous frame's context (previous time, wind, transform, pose and draw data), so displaced geometry has correct motion for TAA. `Vertex` must therefore depend on nothing but its arguments; reading a texture is allowed (the same texture both times).
- **One displaced shape in every pass**: shadows, depth, the scene, blending and impostor baking run the same `Vertex`; baking runs it at rest (`time` 0, no wind, the draw data's defaults).
- `MaterialSurface Surface(SurfaceInput input)`. `SurfaceInput`: `uv0`, `uv1`, `color` (the extra stream's color, or the material color times the instance brightness), `world_normal`, `world_tangent` (from the stream, or derived per pixel as today when there is none), `world_position` (relative to the camera, as the renderer draws), `absolute_position` (the world position in floats, for maps over the world: 1 mm at 16 km), `to_camera`, `pixel`, `is_front_face`, `time`, `instance`, `draw`, `varyings`. `MaterialSurface`: `base_color`, `alpha`, `normal`, `metallic`, `roughness`, `occlusion`, `direct_occlusion`, `emission`, `translucent` (lit through as thin leaves), `custom`. `DefaultSurface(input)` fills it from the vertex alone; the standard material's `Surface` is in the library, so a game can call it and change one field.
- Cut-outs and fades: the engine discards below the material's `alpha_cutoff` and by the level-of-detail fade (`KeptByFade`) after `Surface`, in every pass. In `shadow` and `depth` only the alpha is used; DXC removes the rest of `Surface` from those variants.
- `float3 Light(MaterialSurface surface, LightInput light, ShadingContext context)`, called once for the sun and once for every point or spot light that reaches the pixel. `LightInput`: `kind` (`LIGHT_KIND_SUN`, `LIGHT_KIND_POINT`, `LIGHT_KIND_SPOT`), `to_light`, `color` (arriving, distance and cone applied, **shadow not applied**), `shadow` (sun: cascades times cloud shadow; spot: its shadow; 1 otherwise), `distance`. It returns the light the surface sends to the camera, so it can replace the default term. `DefaultLight` is the engine's (GGX with the diffuse part, thin-leaf light from behind for `translucent`, `direct_occlusion`), written as library functions a game can call in parts.
- `float3 Ambient(MaterialSurface surface, ShadingContext context)`: the light from the sky and the ground, with the sky light map's reflections and the sky occlusion map. `DefaultAmbient` is the engine's.
- After them the engine adds `emission` and the fog and haze (`ApplyDistanceFog`; volumetric fog in front of blended surfaces), unless the material defines `MATERIAL_OWN_FOG` and calls them itself.
- **Colors**: everything is linear and wide-range, as the scene's image. A game that lights in stored sRGB values, as older games did, reads its textures as data (`color 0` in the asset list) and converts with the library's `SrgbToLinear` and `LinearToSrgb` where its formula needs it. There is no gamma mode in the engine.

### Draw data and the extra vertex stream

- **Draw data**: a material may declare `struct MaterialDrawData` (at most 512 bytes) for values that change per draw rather than per material: a grass patch's place and the cylinders that press the blades down, a hit marker. `DrawMesh`, `DrawSkinnedMesh`, `DrawMeshInstances` take it as an optional argument; `Vegetation` per species level, `GroundCover` per layer (`SetDrawData`, for values that change every frame). For motion vectors the engine keeps the previous frame's draw data of a draw with an `object_id` and of every `Vegetation` and `GroundCover` batch.
- **Extra vertex stream** (`MATERIAL_VERTEX_EXTRA`): a second vertex buffer, `MeshVertexExtra`, 64 bytes a vertex: `color`, `tangent` (sign in w) and two `float4` of free data. Models get it from glTF `COLOR_0`, `TANGENT`, `TEXCOORD_2` and `TEXCOORD_3` (Assimp keeps them), code from `MeshData::extra`. A mesh without the stream drawn with such a material is refused with a message naming both. Meshes of the standard material carry no stream, so the 40 bytes of `MeshVertex` do not grow.

### Variants and pipelines

| Draw path | Vertex variants | Fragment variants (opaque) | Fragment variants (blended) |
|---|---|---|---|
| mesh, skinned, instanced | one per path | `shadow`, `depth`, `scene` or `scene_after_depth` | `blend` |
| impostor | the engine's card | `scene` or `scene_after_depth` with the material's `Light` on the baked pictures; `depth` the engine's | none |
| bake (with `impostor`) | the instanced one | `bake` | none |
| terrain | the engine's heights, then `Vertex` | `shadow`, `depth`, `scene` or `scene_after_depth` | none |
| water | the mesh one | `water` (see Terrain and water) | none |

- Only what the renderer can use is made: `scene` with MSAA, `scene_after_depth` without (MSAA is fixed when the renderer is created). A material is one-sided or double-sided, so it needs one cull mode; shadows are drawn without culling.
- Pipelines per opaque material: 3 per draw path, plus 1 for baking and 1 for impostors. The leaves above (mesh, instanced, impostor): 8 pipelines. A blended one: 1 per path. The standard material keeps both cull modes and its runtime switches (normal map, ORM, occlusion map, `normal_up`, `occlusion_direct`, thin foliage), as now, so the engine's own pipeline count does not grow: about 60 at start today, to be measured with the new code in `forest_scene` and in the example.
- **Pipelines are made when the shader is loaded** (`Renderer::CreateMaterialShader`, called by `AssetLibrary::LoadMaterialShader` and before the first model that names the shader is uploaded), on the main thread; never at the first draw. The time is counted in `FrameStats` and printed by `forest_scene` and the example.
- Impostor pictures: color with coverage, normal with occlusion, as now, plus a third picture (RGBA8) when `MaterialCustom` has fields marked for baking (*decision 6*), so that `Light` works on impostors as on the mesh.

## Bindings

SDL GPU gives a stage 16 textures with samplers, 8 storage textures, 8 storage buffers and 4 uniform buffers (`MAX_TEXTURE_SAMPLERS_PER_STAGE` and the others in SDL's `SDL_sysgpu.h`, release 3.4; checked at the source on 2026-11-03). The GTX 980 allows more on both backends, so SDL's numbers are the limit (Direct3D 12 resource binding tier of the card: tier 2, from memory, to be checked; it does not bind SDL). Today a lit fragment shader uses 11 textures (13 in the blend pass), 4 uniform buffers and 1 storage buffer.

Fragment shader of a lit variant, in SDL's order (textures with samplers first, then storage textures, then storage buffers; SDL numbers each kind from 0, and on Vulkan the storage ones follow the samplers in set 2):

| Slots | What |
|---|---|
| textures 0 to 7 | the material's own, in the order the build assigned (unused ones get a dummy); with `MATERIAL_READS_SCENE` slot 7 is the scene's color behind the surface |
| textures 8 to 13 | the frame's: sun shadow cascades (comparison), spot shadows (comparison), sky light map (cube with levels), cloud shadow, sky occlusion, screen-space ambient occlusion |
| textures 14 and 15 | the pass's: `blend` the volumetric fog image and the scene depth; impostors their two baked pictures |
| storage buffer 0 | point and spot lights and their tiles |
| uniform buffers 0 to 3 | frame (with the blend pass's values, moved there from their own buffer), material (engine part, then `MaterialParameters`), draw data, lights |

- **8 material textures** in every variant (8 + 6 + 2 = 16), **7 with `MATERIAL_READS_SCENE`**, whose last slot holds the scene behind the surface. Eight is what the game asks at most and the slots of its model format; its breakable window (7 textures plus the scene behind it) fits exactly. A material that needs more uses a `Texture2DArray` (one slot, any number of layers of one size and format).
- Ambient occlusion was to move to a storage texture to keep the eighth slot for refracting materials (decision 4). SDL GPU refuses a texture that is both sampled and read as storage (an assertion in `SDL_CreateGPUTexture`, checked on 2026-11-03), and the engine's other shaders sample the same image; so it stays a sampled texture in the frame's slots, the fallback this section named.
- Shadows, the sky light map and the fog image need filtering or comparison, so they stay textures with samplers; frame resources of different sizes and formats cannot share an array.
- Vertex shader: textures 0 to 3 the material's vertex textures, 4 the trample map, 5 the terrain heights (terrain path); storage buffer 0 the instance or joint matrices; uniform buffers 0 frame, 1 object, 2 material, 3 draw data.
- **SDL's descriptor heaps and our patches** (`ports/sdl3`, [rendering.md](rendering.md), Backend): SDL copies the whole texture table of a pipeline on every material change, however few slots are bound, so a table of 16 views costs 16 views where today's costs 11: the view heap (65536) then changes after about 4100 material changes on one command buffer instead of 5950. A heap change is correct with the first patch (heaps change before a draw writes anything), only slower; the frame's material changes stay far below that (`forest_scene` at most a few hundred). The second patch writes a sampler table only when a sampler object changes; all material textures share one sampler, so samplers do not grow. Checked again by `descriptor_heap_test` and `many_materials_test` with the new layout.

## Level 2: the HLSL library

Installed with the engine (`include/poligon/shaders/poligon/*.hlsli`, on the include path of `poligon_add_material_shader`), versioned with the contract. Functions take values, never bindings; the bindings, constant buffer layouts and the lights' buffer stay private (`engine/src/render/shaders/internal`).

| Header | What |
|---|---|
| `poligon/material.hlsli` | the contract's structs, `POLIGON_MATERIAL_TEXTURE`, `DefaultSurface`, `StandardSurface`, `DefaultLight`, `DefaultAmbient`, `ApplyNormalMap` |
| `poligon/frame.hlsli` | the frame's values through functions: camera, its previous matrices and jitter, sun direction and color, time, wind, internal and output size |
| `poligon/brdf.hlsli` | `SurfaceReflection` (GGX), `EnvironmentBrdf`, the thin-leaf term |
| `poligon/shadows.hlsli` | `SunVisibility`, `SpotShadow`, `CloudShadow` |
| `poligon/sky_light.hlsli` | `SkyIrradiance`, `SkyRadiance`, `SkyVisibility`, `HorizonSky` |
| `poligon/fog.hlsli` | `ApplyDistanceFog`, `ApplyAerialPerspective`, the volumetric fog in front of a blended surface |
| `poligon/atmosphere.hlsli`, `poligon/clouds.hlsli` | the sky model and the clouds, for passes |
| `poligon/wind.hlsli` | `ApplyWind`, `WindGust` (the engine's wind as functions) |
| `poligon/normals.hlsli`, `poligon/depth.hlsli`, `poligon/color.hlsli`, `poligon/noise.hlsli` | normal map and tangent frame, depth to position and normals from depth, sRGB and luminance, `InterleavedGradientNoise`, hashes, `KeptByFade` |

## Level 3: custom render passes

```cpp
poligon::RenderPassDesc desc;
desc.point = poligon::RenderPassPoint::AfterOpaque;
desc.shader = library.LoadPassShader("forest_fins", error);
desc.targets = {{"fins_color", poligon::TextureFormat::Rgba16Float, 0.5f}};   // owned, per view, half the internal size
const poligon::RenderPassHandle fins = renderer.CreateRenderPass(desc);       // pipelines made here
// each frame, between BeginFrame and EndFrame:
renderer.DrawRenderPass(fins, poligon::FullscreenTriangle{}, &uniforms, sizeof(uniforms));
```

- A pass shader is a vertex and fragment pair or a compute shader (`poligon_add_render_pass_shader`), with textures declared as for materials. A name that is a frame resource is bound by the engine; the others are the pass's own targets or textures the game sets by name.
- What it draws: a full-screen triangle, a mesh with instances, or a compute dispatch; its own uniform buffer; its own targets and buffers, kept per view (window and every render target) so histories work.
- `DrawRenderPass` queues a run for this frame, like `DrawMesh`; the passes of one point run in the order of the calls.

| Point | Where | Resolution | Frame resources it may read |
|---|---|---|---|
| `AfterOpaque` | after the scene, ground strips and decals, before water | internal, jittered | depth, scene color (a copy), motion, ambient occlusion, shadows, cloud shadow, sky occlusion, sky light map |
| `AfterWater` | after water, before clouds and fog | internal | the same, with water in depth and color |
| `BeforeBlend` | after fog, before blended materials | internal | the same, fog image |
| `AfterBlend` | after blended materials, before TAA | internal | the same |
| `BeforeToneMapping` | after TAA, particles and bloom | output | resolved color, depth (upscaled), exposure |
| `AfterToneMapping` | after tone mapping and grading, before 2D overlay | output | the displayable image |
| `AfterOverlay` | after the 2D overlay, before debug windows | output | the displayable image |

- Points before TAA run at the internal size (`render_scale`), with the jittered camera; the frame's constants give the jitter, the previous matrices and both sizes, so a pass that writes color or depth there is anti-aliased with the rest. Later points run at the output size.
- With render targets (`CreateRenderTarget`) the passes run in the target's frame as in the window's, with the target's resources.
- What a point can write: the scene color, its own targets, and depth at `AfterOpaque` (a pass that adds geometry; geometry that should cast shadows is a material on a mesh instead).

## Terrain and water

- **Terrain** gets the same mechanism, as the `terrain` draw path: the engine's vertex part (heights from the height image, patches, skirts) runs first, then the material's `Vertex`. The engine's layer mixing becomes a library function, `SampleTerrainLayers(input)`, which returns the mixed surface of the layers; the built-in terrain material is a `Surface` that calls it. A game's terrain material calls it too and changes the result: snow over the mixed ground by the up-facing part and world-placed masks, wet ground by a map. A `Surface` per layer was rejected: with four layers a pixel it would run four times, and every hook would need the layers' textures in its own slots.
- **Water** too, as the `water` draw path in its own place of the frame (after the scene, reading copies of the scene's color and depth, writing depth, as now). The engine's water becomes a built-in material on it; its waves, refraction, absorption, screen-space reflections and shore fade become library functions (`poligon/water.hlsli`), so a game's sea or river is a material that calls them in its own order. `DrawWater` stays as the call for the built-in one. Running water on meshes is a blended material with `MATERIAL_READS_SCENE` on the `mesh` path, or a water material on a mesh, as fits.

## Asset list and textures

- `shader NAME` (an asset of its own, the source being the built `.pshader`) is cooked into the folder or archive; a model's `material MATERIAL_NAME` block names it with `shader NAME`, sets `parameter NAME VALUES` and `texture NAME ...`. The cooker reads the package's reflection: a name the shader does not have, a wrong number or type of values, or a texture slot of the wrong kind (2D for an array) is an error naming the line; the loader checks the same against the package at load time.
- Textures of a material are taken by name: the glTF images go to the standard names (`base_color`, `normal`, `orm`, `emissive`, `occlusion`) when the shader has them; any other slot is set in the list from an image file or from a model's image (`from normal`, `from base_color`...).
- **Channels** (for every texture, not only models'): `channels` picks, for the output's red, green, blue and alpha, a source channel (`r g b a`) or `0`/`1`; `format` compresses the result: `bc1` (rgb), `bc3` (rgb and alpha), `bc4` (one channel), `bc5` (two channels), `rgba8`. So a normal map's alpha, lost today in BC5, becomes a texture of its own: `texture thickness from normal channels a format bc4 color 0`. `color` says whether the values are sRGB colors. Several textures may come from one image; each is cooked and shared as any other (`shared_textures`, with the channels in the name's hash).
- BC7 (better quality for color with alpha) would need a new library (stb_dxt has no BC7); not planned.

## Build

- Shaders are compiled **only when the game is built**: DXC to DXIL and SPIR-V, as the engine's own today. No compiler at run time; `dxcompiler.dll` is not shipped with a game.
- `poligon_shader_tool`, a program of ours built with the engine (tool side), does one shader:
  1. compiles a **probe** of the material: the switches and `kMaterialDefaults` written into a compute shader's output buffer; DXC folds them into constants, which the tool reads from the SPIR-V (checked on 2026-11-03: `float3(2.89, 3.06, 1.9125)` arrives as the three exact bit patterns). This is how defaults are found, because DXC drops initializers of constant buffer members without a word (checked: neither the DXIL nor its reflection keeps them);
  2. reads names, types, offsets and the textures' order from the DXIL reflection (`IDxcUtils::CreateReflection`, `ID3D12ShaderReflection`, from the `dxcompiler.dll` that compiles anyway);
  3. writes the entry file of each variant (the engine's prelude with the assigned binding numbers, `#include` of the game's file, the engine's main) and compiles each to DXIL and SPIR-V;
  4. checks every variant's counts against what the engine will tell SDL, and writes the `.pshader` and a dependency file (DXC `-MF`), so a change of any included file rebuilds it.
- **Errors**: DXC's own messages point at the game's file and line (checked: an error inside an included file is reported as `leaves.material.hlsl:6:15`). An error DXC reports in a generated file (a function with the wrong signature) is rewritten by the tool into the contract's words with DXC's note that points at the game's line; a test compiles broken shaders and checks the place.
- The engine's own shaders go through the same tool and are embedded in the library as today (byte arrays), so there are still no shader files for the engine at run time; a game's packages are assets.
- **The development package** (`poligon-dev`) gets `poligon_shader_tool`, DXC (`dxc.exe`, `dxcompiler.dll`, `dxil.dll`), the library headers and the two CMake functions, so a game built from the package compiles its shaders with no vcpkg. `dxil.dll` is under Microsoft's own license (`LICENSE-MS.txt` of DXC's releases), not NCSA: to be read before it goes into the package (*decision 8*).
- **Live reload** comes later and is not blocked: a package is a file loaded at run time and its pipelines are made from it, so reloading is building it again, loading it and remaking its pipelines between frames.

## What was checked before choosing (2026-11-03)

- **SDL_shadercross** (github.com/libsdl-org/SDL_shadercross, zlib license; needs SPIRV-Cross, Apache 2.0 from memory, and DXC): its reflection (`SDL_ShaderCross_ReflectGraphicsSPIRV`) reads SPIR-V and gives only the counts SDL needs (samplers, storage textures, storage buffers, uniform buffers) and the names of vertex inputs and outputs; no names of textures or of constant buffer members, no defaults. Its HLSL to DXIL path goes through SPIR-V and SPIRV-Cross, where the engine compiles DXIL directly. It would add a library and give less than DXC already gives, so it is not used; its counts are what the tool checks itself.
- **DXC** (the `directx-dxc` build tool we have, version 1.9.2602): DXIL reflection gives each constant buffer member's name, type and offset and each texture's name, kind and register (seen with `dxc -dumpbin`); textures declared without a register are numbered in the order they are declared (`-auto-binding-space 2`), which is how the build learns the material's order; `-MF` writes a dependency file; errors inside an included file name that file and line. SPIR-V needs `[[vk::combinedImageSampler]]` on a texture and its sampler for SDL's layout, and DXC has no switch that pairs them by itself (hence decision 1). Initializers of constant buffer members are dropped without a warning (hence the probe).

## Contract version

`POLIGON_SHADER_CONTRACT_VERSION` (1 at first) is in `poligon/material.hlsli` and in every package. A package of another major version is refused at load with a message naming it and both versions; a minor version adds only (new fields at the end of a struct, new functions, new points). Stable API: the function names and signatures above, the structs' fields, the switches, `POLIGON_MATERIAL_TEXTURE`, the limits (8 textures, 256 bytes of parameters, 512 of draw data, 64 bytes of the extra stream), the draw paths and the pass points. Not part of it: slot numbers, buffer layouts, the order of the frame's passes other than the points.

## Built-in materials on the same mechanism

The standard material (PBR, cut-out, blended, `normal_up`, `occlusion_direct`, occlusion map on `uv1`, emission, thin leaves), impostor drawing and baking, terrain and water become packages of the engine on this contract. Condition: `forest_scene` and every image test give the same pictures (to the bit, or within thresholds with each difference explained), and medium in the four views stays within the noise.

## Limits

| What | Limit | Why |
|---|---|---|
| material textures | 8 (arrays count as one) | 16 SDL slots minus the frame's and the pass's |
| parameters | 256 bytes | one row of the material's uniform buffer per draw stays small |
| draw data | 512 bytes | 10 cylinders and a patch are 192 |
| extra vertex stream | 64 bytes a vertex | color, tangent, 8 floats |
| vertex textures | 4 | the trample map and terrain heights take the others |
| pass points | 7 | the table above |

## Tests and examples (planned)

Each on both backends, in the style of [building.md](building.md) (small pictures, one renderer per test): `Vertex` with shadows and motion vectors of displaced geometry; `Surface` with textures and parameters from the asset list; `Light` with the default changed; each draw path (mesh, instanced, skinned, `Vegetation` with levels and an impostor baked by the shader, `GroundCover`); blending; every pass point; a render target; a shader that fails to compile with the right place of the error. Examples: `examples/render/material_shader`, `examples/render/custom_pass`.

## Decisions

Accepted by the author on 2026-11-03; each is marked in the text above.

1. Textures declared by one macro, `POLIGON_MATERIAL_TEXTURE(TYPE, NAME)`, because SPIR-V for SDL needs each texture paired with its sampler at one binding and DXC cannot pair them without attributes.
2. Parameters' defaults in `static const MaterialParameters kMaterialDefaults`, read by a probe compile.
3. Our own build tool on DXC's reflection; SDL_shadercross is not used.
4. 8 material textures; ambient occlusion as a storage texture. (Not possible in SDL GPU, see Bindings: the fallback holds, 7 textures for `MATERIAL_READS_SCENE`.)
5. Terrain and water on the same mechanism (draw paths `terrain` and `water`).
6. The material's `Light` on impostors, with up to four custom values in a third picture.
7. An extra vertex stream of fixed layout (64 bytes) instead of attributes the material defines freely.
8. DXC with `dxil.dll` in `poligon-dev`, after reading its license.
