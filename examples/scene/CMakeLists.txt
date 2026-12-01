# A game on Application: a level file with entities and a prefab, run headless for 120 ticks.
poligon_add_example(scene --headless --ticks 120 --level ${CMAKE_CURRENT_SOURCE_DIR}/scene/scene.level
                    --dump-frame ${CMAKE_BINARY_DIR}/test_output/example_scene.png)
target_compile_definitions(example_scene PRIVATE POLIGON_EXAMPLE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/scene")
# Prefabs: changed children, a variant, a change put into the prefab.
poligon_add_example(prefabs)
# Materials as files, over what entities draw.
poligon_add_example(materials ${CMAKE_BINARY_DIR}/test_output/example_materials.png)
# A game run inside another program, tick by tick.
poligon_add_example(game_session ${CMAKE_BINARY_DIR}/test_output/example_game_session.png)
# A trigger, a path, an agent on a navigation mesh, particles.
poligon_add_example(parts)
# A component that points at another entity, and one that needs another.
poligon_add_example(references)
# A level with land: cooked on the first run, with water, plants made by the engine and bodies on it.
poligon_add_example(scene_land --headless --ticks 150 --resolution 640x360 --land ${CMAKE_BINARY_DIR}/test_output/example_scene_land
                    --dump-frame ${CMAKE_BINARY_DIR}/test_output/example_scene_land.png)
target_compile_definitions(example_scene_land PRIVATE POLIGON_EXAMPLE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/scene_land")
# A game as a module: its program and, where the engine's DLL is built, the same game as a DLL in a
# program of the engine's, with the same state hash.
poligon_add_game(example_game_module MAIN game_module/main.cpp SOURCES game_module/game.cpp)
target_link_libraries(example_game_module_code PRIVATE poligon_build_options)
add_test(NAME example_game_module COMMAND example_game_module --headless --ticks 120)
if(TARGET example_game_module_module AND TARGET poligon_dev)
  add_test(NAME example_game_module_dll COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:example_game_module>
           -DHOST=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/poligon_game_host${CMAKE_EXECUTABLE_SUFFIX} -DMODULE=$<TARGET_FILE:example_game_module_module>
           -P ${CMAKE_CURRENT_SOURCE_DIR}/game_module/compare.cmake)
endif()
