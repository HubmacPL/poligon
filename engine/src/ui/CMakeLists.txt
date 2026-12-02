# User interface: a game's HUD and menus on RmlUi, drawn by the renderer's 2D geometry, driven by recorded
# input and game time.
find_package(RmlUi CONFIG REQUIRED)
add_library(poligon_ui STATIC
  ui.cpp
)
target_link_libraries(poligon_ui PUBLIC poligon_core poligon_render RmlUi::RmlUi)
target_link_libraries(poligon_ui PRIVATE poligon_build_options)
