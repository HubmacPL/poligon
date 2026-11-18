# The level editor's document driven from code, without a window.
poligon_add_test(editor_test)
# The editor program opens a level and draws it without a window.
if(TARGET editor)
  add_test(NAME editor_runs_headless COMMAND editor --headless --ticks 2 --level ${CMAKE_CURRENT_SOURCE_DIR}/test.level
           --prefabs ${PROJECT_SOURCE_DIR}/examples/scene/scene/prefabs --dump-frame ${CMAKE_BINARY_DIR}/test_output/editor_headless.png)
endif()
