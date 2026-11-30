# World: terrain and its generator, vegetation and plant rules, water, the level file.
add_library(poligon_world STATIC
  footprints/footprints.cpp
  level/level.cpp
  level/level_land.cpp
  level/land_strokes.cpp
  navigation/navigation.cpp
  particles/particles.cpp
  streaming/streaming.cpp
  terrain/ground_strip.cpp
  terrain/height_map.cpp
  terrain/sky_occlusion.cpp
  terrain/land.cpp
  terrain/terrain.cpp
  terrain/terrain_occlusion.cpp
  terrain/generator/fine_scale.cpp
  terrain/generator/large_scale.cpp
  terrain/generator/maps.cpp
  terrain/generator/terrain_generator.cpp
  vegetation/far_forest.cpp
  vegetation/ground_cover.cpp
  vegetation/plant_rules.cpp
  vegetation/plants.cpp
  vegetation/procedural_grass.cpp
  vegetation/procedural_plants.cpp
  vegetation/trample.cpp
  vegetation/vegetation.cpp
  water/water.cpp
)
target_link_libraries(poligon_world PUBLIC poligon_assets poligon_physics poligon_render)
target_link_libraries(poligon_world PRIVATE poligon_build_options)
# Recast and Detour (zlib): navigation meshes. Their types stay inside navigation.cpp.
find_package(recastnavigation CONFIG REQUIRED)
target_link_libraries(poligon_world PRIVATE RecastNavigation::Recast RecastNavigation::Detour)
# The far forest's strips: one of the engine's material shaders (poligon_embed_material, render's CMakeLists).
poligon_embed_material(vegetation/far_forest.material.hlsl far_forest kFarForestMaterialPackage far_forest_material poligon_world)
