# World: terrain, vegetation and plant rules, water, the level file. Its tool side, poligon_world_build
# (build/): the sources of land (the terrain generator, the general import) and cooking them.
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
  terrain/land_color.cpp
  terrain/terrain.cpp
  terrain/terrain_maps.cpp
  terrain/terrain_occlusion.cpp
  vegetation/far_forest.cpp
  vegetation/ground_cover.cpp
  vegetation/plant_rules.cpp
  vegetation/plants.cpp
  vegetation/procedural_grass.cpp
  vegetation/procedural_plants.cpp
  vegetation/trample.cpp
  vegetation/vegetation.cpp
  water/water.cpp
  water/water_shapes.cpp
)
target_link_libraries(poligon_world PUBLIC poligon_assets poligon_physics poligon_render)
target_link_libraries(poligon_world PRIVATE poligon_build_options)
# Recast and Detour (zlib): navigation meshes. Their types stay inside navigation.cpp.
find_package(recastnavigation CONFIG REQUIRED)
target_link_libraries(poligon_world PRIVATE RecastNavigation::Recast RecastNavigation::Detour)
# The far forest's strips: one of the engine's material shaders (poligon_embed_material, render's CMakeLists).
poligon_embed_material(vegetation/far_forest.material.hlsl far_forest kFarForestMaterialPackage far_forest_material poligon_world)

# The tool side: what makes land (a released game reads cooked patches only).
add_library(poligon_world_build STATIC
  build/generator/fine_scale.cpp
  build/generator/generator.cpp
  build/generator/large_scale.cpp
  build/generator/maps.cpp
  build/land_build.cpp
  build/land_color_build.cpp
  build/land_import.cpp
  build/level_land_build.cpp
)
target_link_libraries(poligon_world_build PUBLIC poligon_world)
target_link_libraries(poligon_world_build PRIVATE poligon_build_options)
# stb_image reads the pictures of an import (its code is in poligon_core).
target_include_directories(poligon_world_build SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
