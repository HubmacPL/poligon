# Editor: the level editor's document (operations that can be undone) and its windows (Dear
# ImGui, ImGuizmo). Tool side: a released game does not link it.
find_package(imguizmo CONFIG REQUIRED)
add_library(poligon_editor STATIC
  commands.cpp
  connection.cpp
  document_commands.cpp
  build_runner.cpp
  script_template.cpp
  command_ui.cpp
  editor_document.cpp
  editor_app.cpp
  app_commands.cpp
  editor_windows.cpp
  editor_tools.cpp
  editor_build.cpp
  thumbnails.cpp
  editor_camera.cpp
  editor_land.cpp
  project_template.cpp
)
target_link_libraries(poligon_editor PUBLIC poligon_scene poligon_debug)
# advapi32 (Windows): who may open the local connection.
target_link_libraries(poligon_editor PRIVATE poligon_build_options poligon_assets_cook imguizmo::imguizmo SDL3::SDL3 advapi32)
