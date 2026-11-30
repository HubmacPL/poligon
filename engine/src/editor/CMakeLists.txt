# Editor: the level editor's document (operations that can be undone) and its windows (Dear
# ImGui, ImGuizmo). Tool side: a released game does not link it.
find_package(imguizmo CONFIG REQUIRED)
add_library(poligon_editor STATIC
  editor_document.cpp
  editor_app.cpp
  editor_camera.cpp
  editor_land.cpp
  project_template.cpp
)
target_link_libraries(poligon_editor PUBLIC poligon_scene poligon_debug)
target_link_libraries(poligon_editor PRIVATE poligon_build_options poligon_assets_cook imguizmo::imguizmo)
