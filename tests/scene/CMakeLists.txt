# The scene without a window: bodies, characters, parents, levels and prefabs as text.
poligon_add_test(scene_test)
# Prefabs: changed children, variants, nesting, apply and revert.
poligon_add_test(prefab_test)
# The scene with cooked assets: a clip and a joint named in the level, a sound, drawn once.
poligon_add_render_test(scene_model_test ${CMAKE_BINARY_DIR}/test_output)
# Project files and new projects.
add_executable(project_test project_test.cpp)
target_link_libraries(project_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME project_test COMMAND project_test ${CMAKE_BINARY_DIR}/test_output)
