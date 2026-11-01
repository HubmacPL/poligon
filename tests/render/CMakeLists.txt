add_executable(render_settings_test render_settings_test.cpp)
target_link_libraries(render_settings_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME render_settings_test COMMAND render_settings_test ${CMAKE_BINARY_DIR}/test_output)

# Pixel-level checks on both graphics backends, with the debug layer on.
poligon_add_render_test(texture_render_test)
poligon_add_render_test(scene_render_test)
poligon_add_render_test(effects_render_test)
poligon_add_render_test(impostor_render_test)
poligon_add_render_test(temporal_aa_test)
poligon_add_render_test(overlay_render_test)
poligon_add_render_test(decal_render_test)
poligon_add_render_test(particle_render_test)
poligon_add_render_test(frame_memory_test)
# One run takes 1.1 GB of the card, which also shows the desktop: two together with other tests
# fill 4 GB, and then Windows moves the card's memory out and back, tests take minutes instead of
# seconds and the computer stops answering (measured with ctest -j 12).
foreach(backend d3d12 vulkan)
  set_tests_properties(frame_memory_test_${backend} PROPERTIES RUN_SERIAL TRUE)
endforeach()
if(POLIGON_ASAN)
  # AddressSanitizer keeps freed memory aside (its quarantine, 256 MB by default) to catch use
  # after free, which looks like growth to this test; a small quarantine leaves only real growth.
  foreach(backend d3d12 vulkan)
    set_tests_properties(frame_memory_test_${backend} PROPERTIES ENVIRONMENT "ASAN_OPTIONS=quarantine_size_mb=8")
  endforeach()
endif()
poligon_add_render_test(render_target_test)
poligon_add_render_test(blend_render_test)
poligon_add_render_test(sky_render_test)
poligon_add_render_test(lights_render_test)
poligon_add_render_test(occlusion_render_test)
poligon_add_render_test(tone_mapping_test)
poligon_add_render_test(instance_brightness_test)
# Writes, cooks and loads its own glTF model with an occlusion map on the second texture coordinates.
poligon_add_render_test(occlusion_map_test ${CMAKE_BINARY_DIR}/test_output)
# Occlusion maps on direct light (Material::occlusion_direct): meshes, impostors, plants.
poligon_add_render_test(occlusion_direct_test ${CMAKE_BINARY_DIR}/test_output)
# The sky's own brightness: the sky, clouds and their mirror image in water against the exposure.
poligon_add_render_test(sky_brightness_test ${CMAKE_BINARY_DIR}/test_output)
# Color lookup tables: identity, a red-blue swap, read from .cube files and the settings file.
poligon_add_render_test(color_lut_test ${CMAKE_BINARY_DIR}/test_output)
