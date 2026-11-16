# Audio: sounds in the world on SDL3_mixer.
add_library(poligon_audio STATIC
  audio.cpp
)
target_link_libraries(poligon_audio PUBLIC poligon_core)
# SDL3_mixer (and SDL3 under it). Their types stay inside audio.cpp.
target_link_libraries(poligon_audio PRIVATE poligon_build_options SDL3_mixer::SDL3_mixer SDL3::SDL3)
