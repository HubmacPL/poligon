# The scene without a window: bodies, characters, parents, levels and prefabs as text.
poligon_add_test(scene_test)
# Prefabs: changed children, variants, nesting, apply and revert.
poligon_add_test(prefab_test)
# The scene with cooked assets: a clip and a joint named in the level, a sound, drawn once.
poligon_add_render_test(scene_model_test ${CMAKE_BINARY_DIR}/test_output)
# Triggers, paths, agents on a navigation mesh, bindings as text.
poligon_add_test(scene_parts_test)
# Materials as files over what entities draw, a shader of one's own exchanged while it is in use.
poligon_add_render_test(material_override_test ${CMAKE_BINARY_DIR}/bin/shaders ${CMAKE_BINARY_DIR}/test_output)
poligon_add_material_shader(material_override_test NAME override_a SOURCE shaders/override_a.material.hlsl)
poligon_add_material_shader(material_override_test NAME override_b SOURCE shaders/override_b.material.hlsl)
# References between entities, components that need others.
poligon_add_test(entity_ref_test)
# Save games: save files, chosen entities put back in place, a state dump read back, modules' state, first ticks.
add_executable(save_game_test save_game_test.cpp)
target_link_libraries(save_game_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME save_game_test COMMAND save_game_test ${CMAKE_BINARY_DIR}/test_output)
# Project files and new projects.
add_executable(project_test project_test.cpp)
target_link_libraries(project_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME project_test COMMAND project_test ${CMAKE_BINARY_DIR}/test_output)
