# The scene without a window: bodies, characters, parents, levels and prefabs as text.
poligon_add_test(scene_test)
# The scene with cooked assets: a clip and a joint named in the level, a sound, drawn once.
poligon_add_render_test(scene_model_test ${CMAKE_BINARY_DIR}/test_output)
