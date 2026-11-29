# A game on Application: a level file with entities and a prefab, run headless for 120 ticks.
poligon_add_example(scene --headless --ticks 120 --level ${CMAKE_CURRENT_SOURCE_DIR}/scene/scene.level
                    --dump-frame ${CMAKE_BINARY_DIR}/test_output/example_scene.png)
target_compile_definitions(example_scene PRIVATE POLIGON_EXAMPLE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/scene")
# A level with land: cooked on the first run, with water, plants made by the engine and bodies on it.
poligon_add_example(scene_land --headless --ticks 150 --resolution 640x360 --land ${CMAKE_BINARY_DIR}/test_output/example_scene_land
                    --dump-frame ${CMAKE_BINARY_DIR}/test_output/example_scene_land.png)
target_compile_definitions(example_scene_land PRIVATE POLIGON_EXAMPLE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/scene_land")
