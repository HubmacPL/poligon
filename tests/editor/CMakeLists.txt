# The level editor's document driven from code, without a window.
poligon_add_test(editor_test)
target_compile_definitions(editor_test PRIVATE POLIGON_FOREST_LEVEL="${PROJECT_SOURCE_DIR}/tools/forest_scene/forest.level")
# The command layer driven from code, without a window.
poligon_add_test(commands_test)
# Commands on many entities, questions about the scene, what is drawn over it, the level check.
poligon_add_test(scene_commands_test)
target_include_directories(scene_commands_test PRIVATE ${PROJECT_SOURCE_DIR}/engine/src/editor)
# Prefabs through commands: saved, changed, applied, taken back, opened, changed beside.
add_executable(prefab_commands_test prefab_commands_test.cpp)
target_link_libraries(prefab_commands_test PRIVATE poligon_editor poligon_build_options)
add_test(NAME prefab_commands_test COMMAND prefab_commands_test ${CMAKE_BINARY_DIR}/test_output)
# The editor's camera keys and mouse, simulated through Dear ImGui without a window.
poligon_add_test(editor_camera_test)
target_include_directories(editor_camera_test PRIVATE ${PROJECT_SOURCE_DIR}/engine/src/editor)
# The editor program opens a level and draws it without a window.
if(TARGET editor)
  add_test(NAME editor_runs_headless COMMAND editor --headless --ticks 2 --level ${CMAKE_CURRENT_SOURCE_DIR}/test.level
           --prefabs ${PROJECT_SOURCE_DIR}/examples/scene/scene/prefabs --data ${CMAKE_BINARY_DIR}/test_output/editor_data_headless --dump-frame ${CMAKE_BINARY_DIR}/test_output/editor_headless.png)
  # A level with land, without a window: cooked and drawn.
  add_test(NAME editor_shows_land COMMAND editor --headless --ticks 2 --level ${CMAKE_CURRENT_SOURCE_DIR}/land.level
           --land ${CMAKE_BINARY_DIR}/test_output/editor_land --data ${CMAKE_BINARY_DIR}/test_output/editor_data_land --camera 290,+4,355,212,-8
           --dump-frame ${CMAKE_BINARY_DIR}/test_output/editor_land.png)
  set_tests_properties(editor_shows_land PROPERTIES PASS_REGULAR_EXPRESSION "land: 16 patches")
  # With a window for some seconds: every window, the handles, and the land built on its thread (a
  # run without a window leaves all of Dear ImGui out).
  add_test(NAME editor_runs_in_a_window COMMAND editor --ticks 300 --resolution 800x450 --show-all --level ${CMAKE_CURRENT_SOURCE_DIR}/land.level
           --land ${CMAKE_BINARY_DIR}/test_output/editor_window_land
           --data ${CMAKE_BINARY_DIR}/test_output/editor_data_window)
  set_tests_properties(editor_runs_in_a_window PROPERTIES PASS_REGULAR_EXPRESSION "land: 16 patches")
endif()
# Add land: the entities go to its middle and onto it, as one step; nothing is then under the ground.
if(TARGET editor)
  add_test(NAME editor_adds_land COMMAND editor --headless --ticks 1 --level ${CMAKE_CURRENT_SOURCE_DIR}/test.level
           --prefabs ${PROJECT_SOURCE_DIR}/examples/scene/scene/prefabs --land ${CMAKE_BINARY_DIR}/test_output/editor_added_land
           --data ${CMAKE_BINARY_DIR}/test_output/editor_data_added --commands ${CMAKE_CURRENT_SOURCE_DIR}/add_land.txt)
  set_tests_properties(editor_adds_land PROPERTIES PASS_REGULAR_EXPRESSION "0 errors.*1 step taken back")
endif()
# Strokes on a land and the look, by commands; saved beside the level and read back.
if(TARGET editor)
  add_test(NAME editor_paints_land COMMAND editor --headless --ticks 1 --level ${CMAKE_CURRENT_SOURCE_DIR}/test.level
           --prefabs ${PROJECT_SOURCE_DIR}/examples/scene/scene/prefabs --land ${CMAKE_BINARY_DIR}/test_output/editor_added_land
           --data ${CMAKE_BINARY_DIR}/test_output/editor_data_painted --commands ${CMAKE_CURRENT_SOURCE_DIR}/paint_land.txt
           WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/test_output)
  set_tests_properties(editor_paints_land PROPERTIES PASS_REGULAR_EXPRESSION "smooth at 520 480[ \r\n]*flatten at 500 520[ \r\n]*editor: land: shown" RESOURCE_LOCK editor_added_land)
  set_tests_properties(editor_adds_land PROPERTIES RESOURCE_LOCK editor_added_land)
endif()
# A land from imported heights, a named map and water, by the editor's commands, on the files land_import_test makes.
if(TARGET editor)
  add_test(NAME editor_imports_land COMMAND editor --headless --ticks 1 --level ${CMAKE_CURRENT_SOURCE_DIR}/test.level
           --prefabs ${PROJECT_SOURCE_DIR}/examples/scene/scene/prefabs --land ${CMAKE_BINARY_DIR}/test_output/editor_imported_land
           --data ${CMAKE_BINARY_DIR}/test_output/editor_data_imported --commands ${CMAKE_CURRENT_SOURCE_DIR}/import_land.txt
           WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/test_output)
  set_tests_properties(editor_imports_land PROPERTIES PASS_REGULAR_EXPRESSION "\"source\":\"heights\".*\"map forest\".*editor: land: shown"
                       FIXTURES_REQUIRED land_import)
endif()
# What a build wrote, read as data.
poligon_add_test(build_output_test)
target_include_directories(build_output_test PRIVATE ${PROJECT_SOURCE_DIR}/engine/src/editor)
# No button without a command (docs/en/editor.md, Commands).
add_test(NAME editor_buttons_have_commands COMMAND powershell -NoProfile -ExecutionPolicy Bypass
         -File ${CMAKE_CURRENT_SOURCE_DIR}/buttons_have_commands.ps1 -Sources ${PROJECT_SOURCE_DIR}/engine/src/editor)
# A running editor driven by another program, without a window and with one.
if(TARGET editor AND TARGET poligon_tool)
  add_test(NAME editor_command_headless COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/editor_command_test.ps1
           -Editor $<TARGET_FILE:editor> -Tool $<TARGET_FILE:poligon_tool> -Folder ${CMAKE_BINARY_DIR}/test_output/editor_command)
  add_test(NAME editor_command_window COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/editor_command_test.ps1
           -Editor $<TARGET_FILE:editor> -Tool $<TARGET_FILE:poligon_tool> -Folder ${CMAKE_BINARY_DIR}/test_output/editor_command_window -Window)
  # One asks for the editor by its project while the other's is running too.
  set_tests_properties(editor_command_headless editor_command_window PROPERTIES RESOURCE_LOCK editor_connection)
  # Lakes drawn on a land: by commands without a window, by clicks on the land with one.
  add_test(NAME editor_draws_lakes COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/lake_drawing_test.ps1
           -Editor $<TARGET_FILE:editor> -Tool $<TARGET_FILE:poligon_tool> -Folder ${CMAKE_BINARY_DIR}/test_output/editor_lakes)
  add_test(NAME editor_draws_lakes_window COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/lake_drawing_test.ps1
           -Editor $<TARGET_FILE:editor> -Tool $<TARGET_FILE:poligon_tool> -Folder ${CMAKE_BINARY_DIR}/test_output/editor_lakes_window -Window)
endif()
# A game's code made, built and exchanged from the editor. A game is built against this build folder, which
# is a package in the plain presets only.
if(TARGET editor AND TARGET poligon_game_host AND NOT POLIGON_ASAN AND NOT POLIGON_ANALYZE)
  foreach(kind headless window)
    set(option "")
    if(kind STREQUAL "window")
      set(option -Window)
    endif()
    add_test(NAME editor_build_${kind} COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/editor_build_test.ps1
             -Bin ${CMAKE_RUNTIME_OUTPUT_DIRECTORY} -Folder ${CMAKE_BINARY_DIR}/test_output/editor_build_${kind} ${option})
    # The other tests that look for a running editor do so by its process or project.
    set_tests_properties(editor_build_${kind} PROPERTIES RESOURCE_LOCK editor_build)
  endforeach()
endif()
# A game's release, made by the tool and by the editor. Likewise in the plain presets only.
if(TARGET editor AND TARGET poligon_tool AND TARGET poligon_game_host AND NOT POLIGON_ASAN AND NOT POLIGON_ANALYZE)
  add_test(NAME project_release COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/release_test.ps1
           -Bin ${CMAKE_RUNTIME_OUTPUT_DIRECTORY} -Folder ${CMAKE_BINARY_DIR}/test_output/project_release -LandLevel ${CMAKE_CURRENT_SOURCE_DIR}/land.level)
endif()
# Versions of Poligon side by side, made of this build folder, and a game moved between them (docs/en/project.md,
# Engine versions). Likewise in the plain presets only.
if(TARGET editor AND TARGET poligon_tool AND TARGET poligon_game_host AND NOT POLIGON_ASAN AND NOT POLIGON_ANALYZE)
  add_test(NAME engine_upgrade COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/engine_upgrade_test.ps1
           -Bin ${CMAKE_RUNTIME_OUTPUT_DIRECTORY} -Folder ${CMAKE_BINARY_DIR}/test_output/engine_upgrade)
  set_tests_properties(engine_upgrade PROPERTIES RESOURCE_LOCK editor_build)
endif()
# A new project builds against this build folder and runs (docs/en/project.md). The build folder is a
# package in the plain presets only.
if(TARGET poligon_tool AND NOT POLIGON_ASAN AND NOT POLIGON_ANALYZE)
  add_test(NAME new_project_builds COMMAND ${CMAKE_COMMAND} -DPOLIGON_BUILD=${CMAKE_BINARY_DIR}
           -DFOLDER=${CMAKE_BINARY_DIR}/test_output/new_project -DGENERATOR=${CMAKE_GENERATOR}
           -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM} -DBUILD_TYPE=${CMAKE_BUILD_TYPE}
           -P ${PROJECT_SOURCE_DIR}/cmake/CheckNewProject.cmake)
endif()
