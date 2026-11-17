# A game on Application: a level file with entities and a prefab, run headless for 120 ticks.
poligon_add_example(scene --headless --ticks 120 --level ${CMAKE_CURRENT_SOURCE_DIR}/scene/scene.level
                    --dump-frame ${CMAKE_BINARY_DIR}/test_output/example_scene.png)
target_compile_definitions(example_scene PRIVATE POLIGON_EXAMPLE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/scene")
