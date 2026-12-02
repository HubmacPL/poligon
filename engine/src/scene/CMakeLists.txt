# Scene: entities with models, bodies, lights, sounds and cameras drawn and simulated by the
# scene's systems; levels and prefabs as text; Application and RunApplication. A layer over the
# other areas, which it uses and never changes. Not part of poligon_runtime: a game that wants it
# links poligon_scene.
add_library(poligon_scene STATIC
  scene.cpp
  scene_text.cpp
  scene_parts.cpp
  scene_refs.cpp
  scene_describe.cpp
  scene_level.cpp
  project.cpp
  game_module.cpp
  application.cpp
)
target_link_libraries(poligon_scene PUBLIC poligon_runtime poligon_ui)
target_link_libraries(poligon_scene PRIVATE poligon_build_options)
