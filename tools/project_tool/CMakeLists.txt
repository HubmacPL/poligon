# poligon.exe: makes a new game project (docs/en/project.md). The target is named poligon_tool, as
# poligon is the whole project.
add_executable(poligon_tool main.cpp)
set_target_properties(poligon_tool PROPERTIES OUTPUT_NAME poligon)
target_link_libraries(poligon_tool PRIVATE poligon_engine poligon_build_options)
