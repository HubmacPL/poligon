# A HUD and a settings menu on RmlUi, used with the pad by a recording, headless.
poligon_add_example(menu --headless --ticks 200 --resolution 1280x720 --replay ${CMAKE_CURRENT_SOURCE_DIR}/menu/menu_walkthrough.txt
                    --dump-frame ${CMAKE_BINARY_DIR}/test_output/example_menu.png)
target_compile_definitions(example_menu PRIVATE POLIGON_EXAMPLE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/menu")
set_tests_properties(example_menu PROPERTIES PASS_REGULAR_EXPRESSION "quality=high master=80 music=90 effects=100 menu_open=1")
