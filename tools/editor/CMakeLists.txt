# The level editor for the engine's own components (docs/en/editor.md).
add_executable(editor main.cpp)
target_link_libraries(editor PRIVATE poligon_engine poligon_editor poligon_build_options)
