# The level editor (docs/en/editor.md). On the engine's DLL, so that it can load games' modules; where
# there is no such DLL (static analysis), on the libraries.
find_package(glm CONFIG REQUIRED)
find_package(flecs CONFIG REQUIRED)
add_executable(editor main.cpp)
if(TARGET poligon_dev)
  target_link_libraries(editor PRIVATE poligon_dev poligon_build_options)
else()
  target_link_libraries(editor PRIVATE poligon_engine poligon_editor poligon_build_options)
endif()
