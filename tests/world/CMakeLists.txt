poligon_add_test(plant_rules_test)
poligon_add_test(particles_test)
poligon_add_test(footprints_test)
poligon_add_test(streaming_test)

add_executable(terrain_generator_test terrain_generator_test.cpp)
target_link_libraries(terrain_generator_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME terrain_generator_test COMMAND terrain_generator_test ${CMAKE_BINARY_DIR}/test_output)

add_executable(height_map_test height_map_test.cpp)
target_link_libraries(height_map_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME height_map_test COMMAND height_map_test ${CMAKE_BINARY_DIR}/test_output)

# Strokes painted on a land: text, patches that meet, only touched ones computed, bodies.
add_executable(land_strokes_test land_strokes_test.cpp)
target_link_libraries(land_strokes_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME land_strokes_test COMMAND land_strokes_test ${CMAKE_BINARY_DIR}/test_output)

# Pixel-level checks on both graphics backends, with the debug layer on.
poligon_add_render_test(vegetation_render_test)
poligon_add_render_test(terrain_render_test)
poligon_add_render_test(ground_cover_test)
poligon_add_render_test(water_render_test)
# Far water at a grazing angle: waves turned roughness, WaterMaterial::reflection and far_color.
poligon_add_render_test(water_far_test)
poligon_add_render_test(terrain_streaming_test)
# The land's color from pictures, cooked with the land and streamed with it (docs/en/terrain.md, The land's color).
poligon_add_render_test(land_color_test ${CMAKE_BINARY_DIR}/test_output)
target_include_directories(land_color_test SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
poligon_add_render_test(height_map_land_test ${CMAKE_BINARY_DIR}/test_output)
# A game's material shader (tests/render/shaders/test_material.material.hlsl) on Vegetation, its
# impostors and ground cover.
poligon_add_render_test(material_paths_test ${CMAKE_BINARY_DIR}/bin/shaders/test_material_world.pshader)
poligon_add_material_shader(material_paths_test NAME test_material_world
                            SOURCE ${PROJECT_SOURCE_DIR}/tests/render/shaders/test_material.material.hlsl)
# A material shader's values over a game's run: the shader's own, a kind of plant's, an impostor's third picture.
poligon_add_render_test(material_values_test ${CMAKE_BINARY_DIR}/bin/shaders/test_shade.pshader ${CMAKE_BINARY_DIR}/test_output)
poligon_add_material_shader(material_values_test NAME test_shade SOURCE shaders/test_shade.material.hlsl)
# Impostors the asset cooker bakes with the list's material shaders ("impostor bake").
poligon_add_render_test(impostor_cook_test ${CMAKE_BINARY_DIR}/bin/shaders/test_shade.pshader ${CMAKE_BINARY_DIR}/test_output)
add_dependencies(impostor_cook_test material_values_test_shader_test_shade)
# A game's material shaders on the terrain and water paths (docs/en/shaders.md).
poligon_add_render_test(material_terrain_water_test ${CMAKE_BINARY_DIR}/bin/shaders)
poligon_add_material_shader(material_terrain_water_test NAME test_ground SOURCE shaders/test_ground.material.hlsl)
poligon_add_material_shader(material_terrain_water_test NAME test_water SOURCE shaders/test_water.material.hlsl)
# A ground shader with more textures than the terrain path has stops the build and says so.
add_test(NAME shader_tool_reports_terrain_textures
         COMMAND poligon_shader_tool material ${CMAKE_CURRENT_SOURCE_DIR}/shaders/broken_terrain_textures.material.hlsl
                 ${CMAKE_BINARY_DIR}/test_output/broken_terrain_textures.pshader --name broken_terrain_textures
                 --library ${POLIGON_SHADER_LIBRARY_DIR} --internal ${POLIGON_SHADER_INTERNAL_DIR}
                 --work ${CMAKE_BINARY_DIR}/test_output/broken_terrain_textures_variants)
set_tests_properties(shader_tool_reports_terrain_textures PROPERTIES LABELS render
  PASS_REGULAR_EXPRESSION "broken_terrain_textures[.]material[.]hlsl: the material declares 6 textures; with MATERIAL_PATH_TERRAIN at most 5")

# The same scene at the origin and 28 km away must look the same (double world positions,
# camera-relative drawing). Small differences come from shadow texels snapped to a world grid;
# the tolerance is the one used between the two graphics backends.
poligon_add_render_test(far_from_origin_test ${CMAKE_BINARY_DIR}/test_output)
foreach(backend d3d12 vulkan)
  set_tests_properties(far_from_origin_test_${backend} PROPERTIES FIXTURES_SETUP far_from_origin_${backend})
  add_test(NAME far_from_origin_looks_the_same_${backend}
    COMMAND image_compare ${CMAKE_BINARY_DIR}/test_output/far_from_origin_${backend}_near.png
            ${CMAKE_BINARY_DIR}/test_output/far_from_origin_${backend}_far.png --channel-tolerance 12)
  set_tests_properties(far_from_origin_looks_the_same_${backend} PROPERTIES FIXTURES_REQUIRED far_from_origin_${backend})
endforeach()

add_executable(land_files_test land_files_test.cpp)
target_link_libraries(land_files_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME land_files_test COMMAND land_files_test ${CMAKE_BINARY_DIR}/test_output)
# Generated land, its patches, ground weights and plants as they were before the land's sources were split out.
poligon_add_test(land_reference_test)
# The general import of land, land without the generator, and old levels as they were.
add_executable(land_import_test land_import_test.cpp)
target_link_libraries(land_import_test PRIVATE poligon_engine poligon_build_options)
target_include_directories(land_import_test SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
add_test(NAME land_import_test COMMAND land_import_test ${CMAKE_BINARY_DIR}/test_output)
set_tests_properties(land_import_test PROPERTIES FIXTURES_SETUP land_import)
poligon_add_render_test(terrain_occlusion_test)
# What an impostor hands a material's Light against the mesh's leaves: the spread of the normals,
# the share of the material under each pixel, translucent.
poligon_add_render_test(impostor_light_test ${CMAKE_BINARY_DIR}/bin/shaders/test_leaf.pshader)
poligon_add_material_shader(impostor_light_test NAME test_leaf SOURCE shaders/test_leaf.material.hlsl)
# The far forest: strips of painted trees beyond the plants' patches.
poligon_add_render_test(far_forest_test ${CMAKE_BINARY_DIR}/test_output)
# A level's whole land: its text, plant settings from the asset list, cooking, bodies, plants made again.
poligon_add_render_test(level_land_test ${CMAKE_BINARY_DIR}/test_output)
