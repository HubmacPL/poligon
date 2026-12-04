# Terrain

The shape of the land as a height map, where it comes from, and how real elevation data becomes game land.

Headers: `poligon/world/height_map.h`, `poligon/world/terrain.h`, `poligon/world/terrain_generator.h`, `poligon/world/water_shapes.h`, `poligon/world/land_import.h` (tool side). Tool: `terrain_tool`. Examples: `examples/world/terrain`, `examples/world/terrain_generator`, `examples/world/simple_land`, `examples/world/land_import`, `examples/world/lake_bed`, `examples/world/river`. Tests: `tests/world/height_map_test.cpp`, `tests/world/terrain_render_test.cpp`, `tests/world/terrain_generator_test.cpp`, `tests/world/land_import_test.cpp`, `tests/world/land_reference_test.cpp`.

**State (2026-12-03):** the terrain's core (drawing, patches and streaming, ground layers from weights, collisions, water) does not know where its data comes from. Land comes from a **source** on the tool side: a height map (flat, from a file, sculpted by brushes) with named maps from pictures and water from a mask or shapes, which is the default and simplest case, or the terrain generator, which simulates uplift, river and slope erosion, raindrops and lakes. Every source gives the same result (heights, named maps, water), cut into patches when the land is cooked; a released game holds no source, only the cooked patches. Rules of ground, plants and ground cover read maps by name. Not done: streams as water, smoothing of the change between patch sizes.

## The core and the sources of land

Decided by the author on 2026-12-03, for a glider game on 32 x 32 km of real data:

| Part | Where | What |
|---|---|---|
| The core | game side, `poligon_world` | drawing, patches and streaming, ground layers from weights, collisions, water, the rules that read maps (`MapConditions`), cooked land read from files (`LandFromFiles`), a level's land (`LevelLand`) |
| The sources | tool side, `poligon_world_build` (`engine/src/world/build/`) | the general import (`land_import.h`), the terrain generator (`GenerateTerrain`, `LoadOrGenerateTerrain`, `FindLakeViewpoint`), land cut from whole maps (`LandFromMaps`) and cooking a level's world (`CookLevelWorld`, `CookLevelLand`, `GenerateLevelTerrain`, the cache) |

- **The common result** is `TerrainMaps` (`terrain_generator.h`): the height map, the map grid, the maps the source gave (the generator's have members of their own, `water_level`, `flow`, `moisture`, `sediment`, `rock`, `water_distance`; any other is in `named_maps`, as `forest` or `field` from an import) and the lakes. A map the source did not give is empty and costs nothing: a patch holds only the maps there are (`TerrainMaps::ListMaps`, `LandInfo::map_names`).
- **Only the tool side makes land.** The editor, `poligon release`, `asset_cooker --level` and tools on `poligon_engine` cook it; a game's program reads the cooked patches (`LevelLand::Open` with `LevelLandSettings::cooker` empty, `ApplicationConfig::land_cooker` empty) and says, when the land is missing or out of date, how to cook it. `poligon release` cooks the levels' lands before it plays them ([project.md](project.md)). An example or tool that wants the old way passes `&CookLevelLand`.
- **Old names stay.** The generator's functions keep their names and their header (`terrain_generator.h`); only their code moved to the tool side, so a program that calls them links `poligon_engine` (or `poligon_world_build`). `LandFromHeightMap` and its `CookLand` stay on the game side, as before: the paused theHunter port's world cooker links `poligon_runtime` alone (the author's decision of 2026-12-03).
- **Large maps:** nothing in the core assumes the size. Land is patches with double world positions, a background a point every 64 m, and windows around the camera; a source makes a small land as the same special case of the same path. Maps of 200 x 200 km are not built now (a source then holds the whole land in memory while it cooks, up to 16385 points a side: 32 km at 2 m), only not blocked.
- **Bit for bit:** `land_reference_test` generates a land, cuts it into patches with ground weights from rules on every generator map, places plants on them, and compares three hashes with the numbers the code gave before the split (written down from a build of commit b328bb7): the same. `terrain_generator_test` still compares its saved file. `forest_scene` (release) built from that commit and after the split, run at the start for 300 ticks, gave the same picture to the bit and printed the same plants, instances and crates. Time at medium (1920 x 1080, GTX 980, best of runs of 800 frames, the two programs alternating, 2026-12-03), before and after: start 9.1 and 9.4 ms, forest 9.2 and 9.2, shore 6.3 and 6.4, back 9.4 and 9.3: within the noise (the same program varied by up to 0.8 ms between runs).

## Land from heights: the simplest land and the general import

A level whose land comes from a height map says `land heights` ([assets.md](assets.md), The level file); `LoadLevelLandHeights` (`land_import.h`, tool side) makes the common result of it when the world is cooked:

```
land heights
land.size 2048 1024            # flat land, meters along x and z (one number: a square); land.height its height
land.heights terrain/h.png     # or heights from a file, relative to the level
land.spacing 2                 # meters between height points (1 by default)
land.map_spacing 4             # meters between map points (2 by default)
land.scale 0.01                # meters per unit of the file; land.offset meters added
land.raw 4097 4097 u16         # a raw file's points along x and z and format (u16, f32; lowest byte first)
land.map forest masks/f.png    # a named map: the picture's brightness, 0 to 1
land.water_mask masks/w.png    # water where a picture is brighter than half
land.water lakes.txt           # water from shapes
land.water_depth 2             # meters dug under the water's middle; land.water_shore 6 over which it deepens
land.water_bed natural         # the bed of lakes that say nothing of theirs: dish (the default) or natural
land.water_bank 0.3            # meters banks stand above the water (0 by default); land.water_bank_slope 2 across per meter down
```

- **The simplest land**, the default of the editor's Add land: flat, then shaped by the brushes (raise, flatten, smooth) and painted with ground layers. A ground layer with `strength 0` lies only where it is painted; layer 0 covers the rest. No generator, no maps, no rules needed. Example: `examples/world/simple_land`.
- **Heights from a file** (`ImportHeightMap`): a PNG of 16 or 8 bits (its first channel, through stb_image), a TIFF (`LoadTiffSamples`: little-endian, uncompressed, in strips, one channel, 8- or 16-bit unsigned or 32-bit float; compressed ones are refused with a reason, the game's script converts them, the author's decision of 2026-12-03) or a raw file of `u16` or `f32` (any other ending; a square from its length when `land.raw` is left out). Height = value x `scale` + `offset`. Row 0 is the land's first edge (z = 0, the north), as in the Geoportal's files.
- **Named maps** (`ImportMaskPicture`): a picture of any size stretched over the whole land, corner on corner, blended between pixels; its brightness 0 to 1 on the map grid. Rules ask for it by name: `map forest 0.5 1 0.05`.
- **Water** (`AddWater`): from a mask (brighter than half) or from shapes, a text file `poligon-water 1` of blocks `water [LEVEL]` and `point X Z` lines (meters on the map; at least three points; even-odd rule). Each joined piece of water is a lake: its level is the level its shape gives, else the lowest ground on its shore (laser data shows a lake as flat ground: the water lies on it); the ground under it is dug down by `water_depth`, deepening over `water_shore` from its edge, never raised (the author's decision of 2026-12-03). It gives `water_level` (one map point past the shore, as the generator's), `water_distance` (a chamfer distance, at most 1000 m) and the lakes, which the core draws as water surfaces like generated ones.
- **Lakes of their own** (2026-12-03): a block of the shapes' file may give its lake `depth` (meters in the middle), `shore` (meters) and `bed` (`dish` or `natural`); what it leaves out is the land's (`land.water_depth`, `land.water_shore`, `land.water_bed`). The file is written back by `WriteWaterShapes` (numbers as short as read back exactly), and drawn in the editor ([editor.md](editor.md), Land, Water).

  ```
  poligon-water 1
  water          # its level from its shore
  depth 6        # 6 m in the middle
  shore 12       # a shallow shelf 12 m wide
  bed natural
  point 130 256
  ...
  ```
- **Beds** (`WaterBed`): a *dish* is what every lake was before: dug `depth` down, deepening over `shore` from the edge, flat beyond. A *natural* bed goes by the distance from the shore (the chamfer distance smoothed over about 2 m): a shelf `shore` meters wide down to a fifth of the depth, then down to the depth at the point farthest from the shore, each part a smooth curve (no step, flat at the middle); it is never deeper than a fifth of the way from the shore to the middle, so a pond 20 m across stays 2 m deep. A *channel* (`bed channel`, 2026-12-04, for rivers above all) goes on under the water at its bank's slope (`bank_slope`) down to `depth` and is flat below, so the water's edge is clear: with a bank of 0.5 m and 1 in 2 the water is 0.5 m deep a meter in. Old files and levels (no `bed` anywhere) keep the dish and give the same land to the bit (`land_import_test` compares two hashes written down from the code of commit d52c3c9); lakes drawn in the editor get `bed natural` (the author's decision of 2026-12-03). `forest_scene` has the generator's lakes, which do not change.
- **Banks** (the author's decision of 2026-12-04): `bank` (meters) and `bank_slope` (meters across per meter down) in a lake's or a river's block, else the land's `land.water_bank` and `land.water_bank_slope` (0 and 2). A lake's level from its shore, a river's from its banks, is `bank` lower, and the ground beside the water comes down to it by `bank_slope` (never raised; up to 60 m out). A lake drawn as a shape is measured from its outline itself, on both sides: the bank rises from the outline and its slope goes on under the water, so the water's edge lies on the outline and not on the steps of the height grid (a lake from a mask is measured from its points). Old files have no bank: the water stands on the ground of its shore as before (laser data shows the water itself). Water drawn in the editor gets banks: a lake 0.3 m and 1 in 8 (a gentle way down), a river 0.5 m and 1 in 2.
- **Water lies on the land as its brushes left it** (the author's decision of 2026-12-03): the level's strokes that change heights (raise, flatten, smooth; [assets.md](assets.md), The level's land) and reach the water (`FindWaterStrokes`, `water_shapes.h`: within 2 m of a shape's rectangle, or of a stroke found before them, since a bay dug by one is water too; with a water mask all of them) are put over the whole land when it is cooked (`PutLandStrokes`), and each lake's water is everything lower than its level joined to it (four neighbors): a bay dug through the shore fills, a bed raised above the level is an island, a hole dug apart from the lake stays dry, and ground exactly at the level does not let the water over (a bay must cut through the shore). The level of a lake and its bed come from the land before the strokes, so brushes never move the level; the patches hold the heights without strokes, which the land puts on when it is read, as before. Water that floods a low valley joined to it is right but easily made by mistake: the editor says when the water is more than twice the drawn outlines (`water.lakes`). Without strokes and with levels from the shores the water is the drawn shapes, as before; a level given above the shore's ground now floods what is lower around it (before: a wall of water).
- **Rivers** (2026-12-03): a `river` block of the same file is a river's axis from its source to its mouth: `point X Z WIDTH` (the width of its water there, meters), and `level L` after a point gives its level there; `depth`, `shore` and `bed` as a lake's, the land's where left out. Each block's number among its kind is its number in the editor (lake N, river N).

  ```
  river
  bed natural
  point 512 40 12      # the source, 12 m wide
  level 100.5          # its level given here
  point 520 300 14
  point 515 950 22     # the mouth
  ```

  - **Its axis** is a smooth curve through its points (`RiverCurvePoint`, `water_shapes.h`: centripetal Catmull-Rom, through every point without loops or overshoot; the author's choice of 2026-12-04 over Bézier curves with handles), so bends are round; a river from data with points close together keeps its course.
  - **Its water**: the axis is cut into stations a few meters apart (half its width, 1 to 20 m); the width goes smoothly between the points. A point is its water within half the width of the axis; its bed is dug as a lake's by the distance from the water's edge (a dish, a natural bed never deeper than a fifth of its half width, or a channel); outside its water its banks are cut down to the level by its `bank_slope` (1 in 2 by default) where the ground stands higher (up to 60 m out; the author's decision of 2026-12-03); water never raises the ground. Where it ends in a lake its bed goes on through the lake's shallows (the deeper of the two beds), so no sill of the lake's shore lies across its mouth; the water there is the lake's.
  - **Its level** at each station (the author's decision of 2026-12-03): between two points with a given level, linear along the axis; elsewhere its `bank` under the lowest ground of the ring just past its water near the station (the points beside its water, as a lake's shore: laser data shows a river as a flat strip, so its banks, not its bed); then never rising downstream, smoothed over seven stations and never above that ring, so it does not spill over a bank. A level given above the banks floods what is lower around, as a lake's; the editor warns, and also of a fall over 5% (rapids and falls are not made).
  - **Joins**: a river whose mouth lies in a lake or in another river's water takes that water's level there, one whose source lies in one too (an outflow); receivers are settled first (a ring of rivers is cut). Water it ends in that stands higher than its own levels would lift it near its mouth (it would flow uphill): `River::raised` says how far, and the editor warns. Its water is drawn from and to that water's edge (`River::start_left` ... `end_right`, along each edge), so transparent water is not drawn twice. Islands, oxbows and weirs are not made (a weir is two rivers with levels).
  - **What it gives**: `TerrainMaps::rivers` (`River`: the stations with their positions, widths and levels, the cut ends, the area of its water) and in the cooked world `LandInfo::rivers` (world file `poligon-world 4`; versions 2 and 3 still read). `water_level` holds the river's level at each of its points, so `water_depth` and `water_distance` know rivers as they know lakes, and the named map `river` is 1 on a river's water (rules may ask for it: `map river 0.5 1 0.1`). The water follows the strokes near it as a lake's does.
  - **Its surface** (`WaterPatchSource`, `poligon/world/water.h`): a ribbon along the axis with a vertex at each edge of each station at its level, so it slopes with the water, independent of the land's grid and cut by the patches of streaming (each patch's piece clipped to its square: a river 30 km long is streamed as the land is); it reaches 1 m past each edge, under the bank. Rivers are drawn before the lakes, those that end higher first. The engine's water widens a ribbon narrower than about a pixel and a half to that, in its vertex stage (`water.material.hlsl`), so a river seen from a glider does not shimmer or break up. The same water as a lake's, without flowing; a slope up to 5% (3 degrees) changes nothing in its reflections, refraction or soft shore, which take the up direction and the depth under each pixel. Lakes pass through that vertex stage unchanged: `forest_scene` (release) gave the same picture to the bit before and after, and at medium (1920 x 1080, GTX 980, best of two runs of 800 frames, alternating, 2026-12-03) start 9.1 and 9.3 ms, forest 9.3 and 9.3, shore 6.4 and 6.5, back 9.6 and 9.6: within the noise.
  - Example: `examples/world/river` (a valley falling 1%, a river from its source to a lake with a stream joining it, levels from the banks; a picture from 300 m up). Tests: `land_import_test` (the river's lines read and written back, wrong ones refused; on sloping land levels never rising, from the banks, the water between the banks, the river ending at the lake's level and the stream at the river's, the stream's water cut at the river's edge, the map `river`, water depth and distance; on flat land the given levels along the axis, the bed dug under them, the banks cut 1 in 2; banks read and written back, a curve through the points bowing off the chord, a lake 0.3 m under flat land with a bank 1 in 8, a river lifted 0.2 m by it and saying so, its bed going on into the lake without a sill; a channel's cross-section) and `editor_draws_lakes`, `editor_draws_lakes_window` (a river drawn, its width dragged, its levels given, built).
- **How brushes met imported water before** (checked 2026-12-03): strokes were put over the cooked patches only, while the water (`water_level`, its surfaces) stayed as cooked: a bed raised above the level poked out of the water but the lake's surface and depth map stayed; a hole dug beside the shore filled with water only within the water's 16 m squares, else stayed dry with no water; plants by depth followed the new heights. Now the water is made again with the strokes when the land is cooked.
- Cooked like generated land: the level's world is cut into patches with the ground weights of its layers (`CookLevelWorld`); `HashLevelWorld` names its settings, the pictures and the height file by size and time, so a changed picture cooks it again, and the shapes' file and the height strokes (when there is water) by what they say: a stroke that changes heights near the water makes the land out of date, a stroke of ground or plants, or one far from the water, does not (the hash's format 5: worlds cooked before are cooked again by the tools). An editor holds the shapes and strokes not saved yet in `Level::held_files`, and the land is cooked with them (`Level::ReadText`). Example: `examples/world/land_import` (heights as 16-bit raw, a forest mask, a lake; trees where forest > 0.5). Example: `examples/world/lake_bed` (a natural lake 6 m deep with a 12 m shelf and a dish, written by `WriteWaterShapes`, a bay dug by a stroke; it prints the bed across the lake, the lakes and where reeds grow). Test: `land_import_test` (every format the same, the mask stretched, water from a mask and from a shape with its level, the depth dug, patches equal to windows of the whole land, read back from cooked files, a named rule planting in the forest only, flat land without maps, a `LevelLand` without a cooker, the old levels as they were; old water files to the bit; the shapes' new lines read and written back, wrong ones refused with their line; a dish of its own depth and one of the land's, a natural lake 6 m deep in the middle, 0.28 m 3 m from the shore, never changing by more than 0.3 m a meter, a small pond shallower; reeds only where the new bed is 5 to 50 cm deep; with strokes held in the level: the level unchanged, an island, a bay, a dry hole, a smoothed bed; height strokes make the land out of date and ground strokes do not; held shapes used in place of the file), `editor_imports_land` (the editor's commands) and `editor_draws_lakes`, `editor_draws_lakes_window` (lakes drawn in the editor).
- **Not in the engine:** the Geoportal's and BDOT10k's own formats; the game's script turns them into these files. The TIFF reader and `HeightMap` stay.

## Drawing

```cpp
poligon::TerrainConfig config;
config.origin = {-3000.0f, -280.0f, -3000.0f};       // world position of the map's first point
config.material.colors = renderer.CreateTextureArray(layer_colors, 4);         // one image per layer
config.material.normals = renderer.CreateTextureArray(layer_normals, 4, data); // data: is_color = false
config.material.layer_count = 4;
config.material.weights[0] = renderer.CreateTexture(weights[0], data);         // from MakeTerrainLayerWeights
poligon::Terrain terrain(renderer, height_map, config);
// every frame, between BeginFrame and EndFrame:
terrain.Draw(camera);
```

- The land is not one mesh. It is drawn as square **patches** from a tree of squares: the whole map is one square; a square nearer to the camera than its size times `TerrainConfig::detail` is split into four, down to the smallest size (64 cells of the height map). Under the camera there is a vertex per map point; a hillside kilometers away is a few coarse squares. A 6 x 6 km map with a point every meter is 36 million points and is drawn with a few hundred patches.
- Every patch is the same flat grid mesh of 64 x 64 cells. The vertex shader (the terrain path's, `entry_vertex_terrain.hlsli`) lifts each vertex to the land's height, read from an image that holds the whole map on the graphics card (16 bits per point: 72 MB for 6000 x 6000). No mesh is ever built from the map.
- Where a fine patch meets a coarse one, their edges do not match exactly. Each patch has a **skirt**, a rim hanging down, that hides the gaps.
- The direction the ground faces is worked out per pixel from the height image (`SampleTerrainLayers` in `poligon/terrain.hlsli`), so distant coarse patches are shaded as finely as near ones.
- Look (`TerrainMaterial`): up to eight ground layers mixed by weight images (see Ground layers below); each texture is read at its own size and `far_tile_scale` times larger (7 by default), and the larger reading takes over with distance, which hides the repetition; slopes between `steep_start_degrees` and `steep_end_degrees` fade to `steep_color` (in the weight mode only).
- Lighting is shared with meshes (`lighting.hlsli`): sun, shadows in all four cascades, sky light, ambient occlusion, fog.
- `Terrain::GetHeight(x, z)`, `GetNormal`, `GetSlopeDegrees` answer for world positions; `GetStats()` counts patches by size.
- Under `Terrain` is `Renderer::CreateTerrain` / `DrawTerrain(terrain, material, patches, count)`; all patches of a call cost one draw call per pass and each is culled on its own.

## What hills hide

`TerrainOcclusion` (`poligon/world/terrain_occlusion.h`) leaves out of the picture what the land hides (occlusion culling by terrain). Our own code: no library covers a height field seen from one point and tested against boxes on the processor. Example: `examples/world/terrain_occlusion`.

- The horizon: from the camera, in 512 directions, the land is followed out to 4096 m in steps of half the floor's spacing (32 m), and each step keeps the steepest slope (rise over distance) of the land so far. Built on the processor, rebuilt only when the camera has moved more than 0.25 m; deterministic, nothing is read back from the graphics card.
- It is built from `LandInfo::occlusion_floor`: at the background's points (64 m apart), the lowest height of the land within 64 m of each (over the four squares around it; `MakeOcclusionFloor`, made when the land is cooked, `poligon-world 2`). Blended between its points it never rises above the land, so the horizon may be lower than the real one, never higher, and nothing visible is left out. Ridges narrower than about 128 m are lost from it.
- `IsHidden(box)`: true when the box lies below the horizon in every direction its footprint covers, measured only against land nearer than the box (two steps of margin); its steepest slope from the eye is that of its top at its nearest distance (top above the eye) or its farthest (top below).
- `Vegetation::SetOcclusion` and `Terrain::SetOcclusion`: hidden plant cells and land squares are drawn as shadow casters only, as cells out of view already were (`InstanceOptions::draw_in_view` false; `Renderer::DrawTerrain` takes the options too), so shadows do not change. Counted in `VegetationStats::cells_hidden_by_terrain` and `TerrainStats::patches_hidden`. `forest_scene` uses it for the trees, the ground cover and the land; the word `noocclusion` turns it off, and it prints what was hidden.
- Gain on the GTX 980 at 1920 x 1080 (800 frames, with against without): 0 to 0.1 ms in medium and 0.1 to 0.3 ms in high in the four measured views and two views with a ridge in front (`0 400 0 0`: 1511 of 4140 cells hidden; `400 -400 180 0`: 926). Small, because what hills hide here is mostly far trees drawn as impostors, already cheap; it will matter more with more detail far away.
- Test: `tests/world/terrain_occlusion_test.cpp` (the floor never rises above the land; behind a hill 50 m high and 300 m wide a box is hidden, in front of it not, a tower rising above its top not, nothing without a floor; a plant cell behind it is not drawn in the picture while the one in front is: 4 instances in view of 8; both backends).

## Physics

- `PhysicsWorld::AddHeightField(heights, size, spacing, origin)` makes ground from a square grid of heights. A walking character, bodies and rays treat it like any other ground.
- For a large map, give physics only the part where things happen (`CropHeightMap`): `forest_scene` uses 1 x 1 km around the player's start, with fences at its edge.

## In forest_scene

`forest_scene` generates the default land on its first run and loads it from `build/terrain_cache` afterwards. The player starts on gentle ground 150 to 500 m from the largest lake, as high above it as possible (up to 40 m) while the lake's middle stays in view, looking at it; the world's origin is there. Seven ground layers follow the maps: mossy forest floor everywhere, dry litter in patches on drier ground, grass in clearings, mud where water gathers and along the shore, sand and gravel on the shore line and in shallow water, small stones on the lake bed, rock on steep ground. Plants come from the plant rules of its level and are streamed around the camera ([vegetation.md](vegetation.md), [streaming.md](streaming.md)), none on slopes over 33 degrees or in a lake, with a clearing from the start down to the lake. The lakes are water surfaces (`CreateLakeSurfaces`, see the water stage in [rendering.md](rendering.md)). Trees cast shadows up to 65 m. Choosing the start and the clearing are the scene's own code.

## Generated land

Header: `poligon/world/terrain_generator.h`. Example: `examples/world/terrain_generator`. Test: `tests/world/terrain_generator_test.cpp`. Since 2026-10-15 `forest_scene` stands on generated land; the Batorz data and the TIFF reader stay.

The generator simulates the processes that shape real land instead of adding noise. No library fitted (checked on 2026-10-15: fastscapelib is GPL-3, RichDEM has no license, SimpleHydrology is MIT but makes no lakes, FastNoise2 is MIT but its SIMD paths are not bit-repeatable), so it is our own code after these publications:

1. **Large scale**, on a coarse grid (`coarse_spacing`, 4 m): the run starts from older rolling hills (`initial_relief`, `initial_hill_size`). The crust rises (`uplift`, 55 to 100% of it in broad patches); rivers cut in by the stream power law E = K A^m S (`erodibility`, `area_exponent`), solved implicitly from the outlets upstream (Braun and Willett 2013), so any time step is stable; slopes creep (`hillslope_diffusion`); water routes over the land with every hollow filled to its rim (Priority-Flood with epsilon, Barnes, Lehman and Mulla 2014), and sediment carried into a filled hollow settles there. Late in the run (`basin_start`) a few irregular basins stop rising (`basin_count`, `basin_radius`, `basin_sinking`), as land does over faults or melting ice; lakes form in them. Outlet edges (`outlet_edges`) stand for land that goes on beyond the map: they keep the old hills' heights and rise slowly, so no cliff forms along them. The result is scaled to `relief` meters.
2. **Fine scale**, on the height grid (`spacing`, 1 m): the coarse land is interpolated (Catmull-Rom), gets bumps of `detail_height` (smaller on flat ground), loose material slides wherever the slope passes `talus_degrees` (thermal erosion, Musgrave, Kolb and Mace 1989), then `droplets_per_square_meter` raindrops run downhill for up to `droplet_steps` meters, cutting rills and gullies and dropping material where they slow down (Beyer 2015). Each drop's speed and its cut per step are limited, and erosion fades out near the map's edge: without that a steep wall feeds itself into a pit hundreds of meters deep (it happened once, on the full map).
3. **Maps**, on the map grid (`map_spacing`, 2 m): `water_level` (the lakes: hollows filled to their rims, kept if at least `min_lake_area` and `min_lake_depth`; the level reaches one point past the shore so that the shore follows the 1 m heights), `flow` (square meters that drain through each point, routed through lakes), `moisture` (from the topographic wetness index ln(a / tan slope), Beven and Kirkby 1979, raised near water), `sediment` (meters laid down by lakes, slides and raindrops), `rock` (steep ground without loose cover, and scoured ground), `water_distance`, and the list of `lakes` (middle, level, area, depth). `TerrainMaps::Sample` and `GetWaterDepth` read them at any place.

- **Repeatable:** one thread, our own random numbers (SplitMix64) and noise, no fast-math. The same settings give the same land to the bit; `terrain_generator_test` generates twice and compares a hash of every map, and also checks a saved file. The debug and release builds gave the same hash.
- **Time and size:** the default 6 x 6 km takes about three minutes in the `release` build (the large scale about two, the raindrops most of the rest). `LoadOrGenerateTerrain(settings, folder, maps, generated, error)` keeps the result in a file named by a hash of the settings and of the generator's version (`kGeneratorVersion`, raised whenever the output changes) and loads it in a fraction of a second; the file is 344 MB (heights and six maps as 32-bit numbers). `forest_scene` and `terrain_tool` keep it in `build/terrain_cache`.
- **The default land:** relief 110 m, valleys branching every few hundred meters, 89% of it gentler than 10 degrees and almost nothing steeper than 25 (the land is soft and old, like the loess uplands around Batorz), two lakes of 0.2 and 0.5 km2, about 8 m deep. No bare rock shows on such land; the rock layer covers only the few steep walls.
- **Why 6 x 6 km at 1 m:** the same as the Batorz map, so terrain drawing, physics and the measured frame times stay comparable; the large-scale stage at 4 m is what keeps the time to minutes (at 1 m it would be 16 times longer).
- **Simplifications:** the river network is fixed by the large-scale grid, so channels narrower than about 8 m come only from raindrops; lakes have no outflow of their own beyond spilling at the rim, and water does not evaporate; there are no glaciers, no rock layers of different hardness and no meandering rivers; streams are not water surfaces yet (only lakes).

## Ground layers

- `TerrainMaterial` mixes up to 256 layers (`kMaxTerrainLayers`: a layer index is a byte), all in one texture array; the weight mode uses layers 0 to 7. A texture array of 256 layers works on Direct3D 12 and Vulkan (the test draws layers 200 and 255). Their textures are two texture arrays (`Renderer::CreateTextureArray`, all images of one size: `colors`, `normals`), and `tile_sizes` gives each layer's repeat in meters. Which layer lies where comes in one of two modes, both as images stretched over the whole height map, one pixel per map point:
  - **Weights** (the default): two weight images (`weights`, RGBA = layers 0 to 3 and 4 to 7, `kMaxTerrainWeightLayers` = 8) say how much of each layer lies where, filtered between pixels. For up to eight layers, and what `MakeTerrainLayerWeights` and cooked land patches make.
  - **Layer indices**: `layer_indices` holds four layer numbers per pixel (RGBA8 bytes, 0 to 255) and `layer_weights` how much of each, in the same channels. The expected input: weights adding up to 255, the strongest first, an unused channel with weight 0 (its number then does not matter, 255 included); the shader scales the four to add up to 1 anyway (the fourth is not taken as 1 minus the others). The steep color is not laid over this mode: its maps say what lies on steep ground too. Used whenever `layer_indices` is set; `weights` are then ignored. For more than eight layers, or ground made elsewhere as "material number per point". Both images are created with `is_color = false` and without mipmaps; they are read without filtering (blending numbers would make up layers). For a smooth border the shader reads the four pixels around a spot, merges equal layers (also when neighbors keep a layer in different channels), weighs the pixels by distance and keeps the four strongest layers, so at most four layers are textured per pixel, as with weights where four meet.
- A streamed terrain takes either mode per patch: `Terrain::SetPatch(patch, heights, ground)` with a `TerrainPatchGround` (two weight images, or layer indices with their weights; the old `SetPatch(patch, heights, weights)` still works), passed on to `Renderer::SetTerrainPage`. All patches of one terrain use one mode. Cooked land holds either in its patches (`LandPatch::layer_indices`, patch files of version 2), and `TerrainPatchSource` passes them on; land from a height map gets them from the game ([streaming.md](streaming.md), "Land from a height map"). The far background stays in the material's mode (`layer_indices` stretched over the whole land, or the land's background weights).
- Per layer data (1 / tile size, and where the near and the far repeat stand at the camera) is not in the material's uniform buffer but in a storage buffer filled each frame, `layer_count` entries of 32 bytes for every terrain drawn (256 layers: 8 KB), so the uniform buffer keeps only a few numbers whatever the layer count. Measured on 2026-10-27 in forest_scene (medium, weights, 1920 x 1080, best of three interleaved runs of 800 frames) before and after the layers left the uniform buffer: start 8.3 and 8.4 ms, forest 8.2 and 8.3, shore 6.1 and 6.1, back 8.6 and 8.6, within the noise.
- Cost, measured on `forest_scene` (medium, 1920 x 1080, GTX 980, best of two runs of 800 frames; the word `groundindices` gives its land's ground as layer indices, the four strongest of eight weights): in the four views (start, forest, shore, back) weights 11.8, 12.5, 9.4 and 11.0 ms, layer indices 12.8, 11.2, 7.4 and 10.1 ms, and the program of release 0.1.0 (before both modes shared one shader path) 10.6, 11.5, 9.3 and 11.0 ms, measured on 2026-10-27 interleaved, three rounds. The differences go both ways and stay within the noise, which on that day was over 1 ms (the same 0.1.0 program measured 6.1 to 8.5 ms on 2026-10-26); the gathering of four points costs about as much as the eight weight reads it replaces.
- `MakeTerrainLayerWeights(maps, rules, count, seed, weights)` fills the weight images from the land's maps: a `TerrainLayerRule` per layer gives soft ranges (`TerrainRange`: low, high, fade) of slope, height, moisture, sediment, rock, flow (log10 of square meters), distance to water and water depth, of named maps (`map NAME low high fade`, `MapConditions::named`), optional noise patches (`patch_size`, `patch_cover`) and a `strength` (0: only where painted). The conditions multiply, the weights at each point are scaled to add up to 1, and where no rule holds layer 0 covers. Slope, height, distance to water and depth hold on any land (without water anywhere the distance is 1000 m and the depth 0); a condition on a map the land does not have is not met.
- The shader (`SampleTerrainLayers` in `poligon/terrain.hlsli`, drawn by the engine's terrain shader `terrain.material.hlsl`; a game's own ground: [shaders.md](shaders.md), Terrain path) reads every layer with a weight at the pixel, near and seven times larger as before, and blends them by **height**: each layer stands as high as its weight plus the brightness of its texture there, and only layers within a short step of the highest show. Borders then look like stones poking out of sand rather than a fade. Texture reads use gradients worked out before the branches, so mipmaps stay right where layers change from pixel to pixel.
- Without textures the ground is white, without weights layer 0 covers; the steep color still works (`steep_start_degrees` 90 turns it off when a rock layer covers steep ground).
- Weights are read at the finest level only; very far away they can shimmer a little (TAA hides most of it). In `forest_scene` the layer textures are cooked assets, 2048 x 2048 and block-compressed (colors BC1, normal maps BC5).
- Test: the layer part of `tests/world/terrain_render_test.cpp` (weights; layer indices above 8, a point of two layers, a smooth border between layers kept in different channels), a patch given layer indices in `tests/world/terrain_streaming_test.cpp`, and the weights part of `tests/world/terrain_generator_test.cpp`. Example: `examples/world/terrain` draws the land a second time with 12 layers by index.

## A height map streamed by a game's own code

`LandFromHeightMap` (`poligon/world/land.h`, game side) streams land from a height map held by the game, with each patch's ground (weights or layer indices) from the game; there are no lakes and no maps. Details: [streaming.md](streaming.md). A level's land from heights (above) is the simpler way and has rules, maps and water.

## Height maps

- A `HeightMap` is a grid of heights with the same distance (`spacing`, meters) between neighboring points in both directions. x runs along a row, z from row to row; row 0 is the north edge of real data, so north is -Z, as elsewhere in the engine.
- `GetHeight(x, z)` blends the four points around a place; `GetNormal`, `GetSlopeDegrees` (0 level, 45 as steep as it is far), `GetHeightRange`.
- `MakeNoiseHeightMap(width, depth, spacing, seed, hill_size, hill_height)` makes rolling hills that are the same for the same arguments.
- Files: `SaveHeightMap` / `LoadHeightMap` use Poligon's own format, a line of text (`poligon-heightmap 1 WIDTH DEPTH SPACING`) followed by 32-bit floats. A 6000 x 6000 map is 137 MB and loads in a fraction of a second.

## Real elevation data

Source: Poland's Geoportal (GUGiK), the elevation model from airborne laser scanning, one height per meter, bare ground without trees and buildings. The Geoportal says it is free of charge and may be used for any purpose.

- Service (WCS 2.0.1): `https://mapy.geoportal.gov.pl/wss/service/PZGIK/NMT/GRID1/WCS/DigitalTerrainModelFormatTIFF`, coverage `DTM_PL-KRON86-NH_TIFF`.
- Coordinates are in the Polish grid EPSG:2180. In a request, `SUBSET=x(...)` is the **easting** and `SUBSET=y(...)` the **northing**; the other way round gives a file full of zeros and no error.
- `SCALEFACTOR=0.5` returns every second meter.
- The answer is a TIFF with one uncompressed 32-bit float per pixel. `LoadHeightMapFromTiff` reads exactly that and nothing else; it is not a general TIFF reader.
- Ask for pieces of at most 3 x 3 km. One request for 12 x 12 km came back with its eastern half empty.
- A few points come back as 0 ("no data"). `FillMissingHeights` gives them the average of their neighbors.

## The tool

```
terrain_tool join OUT.heights SPACING COLUMNS ROWS FOLDER PREFIX   join tiles PREFIX_c<column>_r<row>.tif, fill pinholes
terrain_tool rescale IN.heights OUT.heights HORIZONTAL VERTICAL    real land -> game land
terrain_tool preview IN.heights OUT.png                            a picture of the relief, lit from the north-west
terrain_tool info IN.heights                                       size, height range, how steep the land is
terrain_tool generate CACHE PREVIEWS [NAME=VALUE ...]              generate (or load) land, write pictures of it and its maps
```

`generate` takes any setting of `TerrainGeneratorSettings` as NAME=VALUE (for example `seed=7 size=2048 erosion_steps=100`) and writes `relief.png` (lit from the north-west, lakes blue), `detail.png` (the middle 1024 x 1024 m at one pixel per meter), `flow.png`, `moisture.png`, `sediment.png` and `rock.png`. It is how the generator is tuned: a 2 x 2 km land takes 20 seconds.

`rescale` with HORIZONTAL 0.5 halves all distances and keeps the heights: a 12 km square becomes 6 km and every slope gets steeper (45 degrees becomes 63). The lowest point is moved to height 0.

## The first real map: Batorz

In `poligon-assets/source/terrain/batorz` (outside the repository):

- `tiles/`: 16 tiles of 3 x 3 km, one height every 2 m, 137 MB, downloaded on 2026-10-14. The square is 12 x 12 km around 50.861443 N, 22.496135 E (EPSG:2180: east 739948 to 751948, north 332549 to 344549).
- `batorz_real_2m.heights`: the tiles joined, 6000 x 6000 points; heights 218.8 to 320.7 m; 21 pinholes filled.
- `tiles_1m/` and `batorz_6km_1m.heights`: the middle 6 x 6 km with a height every meter (4 tiles, 137 MB, downloaded on 2026-10-14; 6000 x 6000 points, heights 226.0 to 316.1 m, no pinholes). **This is the map the game uses, at scale 1:1.**
- `batorz_6km_2m.heights`: the same area cut from the 2 m data; a spare.
- `batorz_preview.png`: the relief: a river valley through the middle and loess gullies on both sides.

How steep it is, from 40000 places:

| | under 10 degrees | 10 to 25 | 25 to 45 | over 45 |
|---|---|---|---|---|
| real | 83.6% | 13.9% | 2.4% | 0.1% |
| squeezed to 0.7 | 72.3% | 22.6% | 4.4% | 0.7% |
| squeezed to 0.5 | 59.4% | 30.6% | 7.8% | 2.1% |

The walking character climbs up to 50 degrees, so at 0.5 about a fiftieth of the land is walls: the sides of the gullies.
