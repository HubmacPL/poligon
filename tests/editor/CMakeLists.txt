# The level editor's document driven from code, without a window.
poligon_add_test(editor_test)
# The editor program opens a level and draws it without a window.
if(TARGET editor)
  add_test(NAME editor_runs_headless COMMAND editor --headless --ticks 2 --level ${CMAKE_CURRENT_SOURCE_DIR}/test.level
           --prefabs ${PROJECT_SOURCE_DIR}/examples/scene/scene/prefabs --dump-frame ${CMAKE_BINARY_DIR}/test_output/editor_headless.png)
  # A level with land, without a window: cooked and drawn.
  add_test(NAME editor_shows_land COMMAND editor --headless --ticks 2 --level ${CMAKE_CURRENT_SOURCE_DIR}/land.level
           --land ${CMAKE_BINARY_DIR}/test_output/editor_land --dump-frame ${CMAKE_BINARY_DIR}/test_output/editor_land.png)
  set_tests_properties(editor_shows_land PROPERTIES PASS_REGULAR_EXPRESSION "land: 16 patches")
  # With a window for some seconds: every window, the handles, and the land built on its thread (a
  # run without a window leaves all of Dear ImGui out).
  add_test(NAME editor_runs_in_a_window COMMAND editor --ticks 600 --show-all --level ${CMAKE_CURRENT_SOURCE_DIR}/land.level
           --land ${CMAKE_BINARY_DIR}/test_output/editor_window_land)
  set_tests_properties(editor_runs_in_a_window PROPERTIES PASS_REGULAR_EXPRESSION "land: 16 patches")
endif()
