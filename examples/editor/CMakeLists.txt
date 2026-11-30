# The level editor driven from code: adds to the scene example's level and saves it.
poligon_add_example(editor ${CMAKE_BINARY_DIR}/test_output/example_editor.level)
target_compile_definitions(example_editor PRIVATE POLIGON_EXAMPLE_FOLDER="${PROJECT_SOURCE_DIR}/examples/scene/scene")
# The editor's commands run from code.
poligon_add_example(commands)
# A game's project: made, its title, version and icon, its release.
poligon_add_example(project ${CMAKE_BINARY_DIR}/test_output/example_project)
