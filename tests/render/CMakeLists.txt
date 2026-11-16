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
poligon_add_render_test(blended_model_test ${CMAKE_BINARY_DIR}/test_output)
poligon_add_render_test(ground_strip_test)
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

# Shadows focused ahead of the camera (Environment::shadow_focus_ahead): a pole behind the camera.
poligon_add_render_test(shadow_focus_test)
# The sun's highlight color and ambient light from two colors in a game's shader (HemisphereAmbient).
poligon_add_render_test(sun_light_test ${CMAKE_BINARY_DIR}/bin/shaders/test_hemisphere_ambient.pshader)
poligon_add_material_shader(sun_light_test NAME test_hemisphere_ambient SOURCE shaders/hemisphere_ambient.material.hlsl)

# View models: a first-person weapon with its own angle of view, in front of the scene.
poligon_add_render_test(view_model_test)
# Contrast adaptive sharpening after tone mapping (AMD FidelityFX CAS).
poligon_add_render_test(adaptive_sharpen_test)
# A game's final grade of the picture at BeforeToneMapping: "bloom" and "exposure" for render passes.
poligon_add_render_test(final_pass_test ${CMAKE_BINARY_DIR}/bin/shaders/test_final_grade.pshader)
poligon_add_render_pass_shader(final_pass_test NAME test_final_grade SOURCE shaders/final_grade.pass.hlsl)

# A game's material shader (docs/en/shaders.md), built by poligon_shader_tool like a game's.
poligon_add_render_test(material_shader_test ${CMAKE_BINARY_DIR}/bin/shaders/test_material.pshader
                        ${CMAKE_BINARY_DIR}/bin/shaders/test_extra.pshader)
poligon_add_material_shader(material_shader_test NAME test_material SOURCE shaders/test_material.material.hlsl)
poligon_add_material_shader(material_shader_test NAME test_extra SOURCE shaders/test_extra.material.hlsl)
# Shaders that do not compile stop the build with a message naming the shader's own file and line.
foreach(broken body signature)
  add_test(NAME shader_tool_reports_${broken}
           COMMAND poligon_shader_tool material ${CMAKE_CURRENT_SOURCE_DIR}/shaders/broken_${broken}.material.hlsl
                   ${CMAKE_BINARY_DIR}/test_output/broken_${broken}.pshader --name broken_${broken}
                   --library ${POLIGON_SHADER_LIBRARY_DIR} --internal ${POLIGON_SHADER_INTERNAL_DIR}
                   --work ${CMAKE_BINARY_DIR}/test_output/broken_${broken}_variants)
  set_tests_properties(shader_tool_reports_${broken} PROPERTIES LABELS render)
endforeach()
# The output decides (the tool's own exit code is 1 in both).
set_tests_properties(shader_tool_reports_body PROPERTIES
  PASS_REGULAR_EXPRESSION "broken_body[.]material[.]hlsl:9:[0-9]+: error: use of undeclared identifier 'no_such_value'")
set_tests_properties(shader_tool_reports_signature PROPERTIES
  PASS_REGULAR_EXPRESSION "shader contract.*broken_signature[.]material[.]hlsl:6:[0-9]+: note")

# How SDL changes descriptor heaps within a command buffer; drives SDL GPU directly with these shaders,
# compiled and embedded as the engine's are (poligon_embed_shader in engine/src/render).
find_package(SDL3 CONFIG REQUIRED)
find_package(directx-dxc CONFIG REQUIRED)
set(heap_shader_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/descriptor_heap_shaders)
set(heap_shader_headers)
foreach(shader cell.vert:vs_6_0:kCellVert one_sampler.frag:ps_6_0:kOneSamplerFrag eleven_samplers.frag:ps_6_0:kElevenSamplersFrag
        seven_buffers.frag:ps_6_0:kSevenBuffersFrag three_samplers.comp:cs_6_0:kThreeSamplersComp)
  string(REPLACE ":" ";" parts ${shader})
  list(GET parts 0 file)
  list(GET parts 1 profile)
  list(GET parts 2 symbol)
  string(REPLACE "." "_" header ${file})
  set(input ${CMAKE_CURRENT_SOURCE_DIR}/descriptor_heap/${file}.hlsl)
  set(embed ${CMAKE_SOURCE_DIR}/cmake/EmbedBinary.cmake)
  add_custom_command(
    OUTPUT ${heap_shader_dir}/${header}_dxil.h ${heap_shader_dir}/${header}_spirv.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${heap_shader_dir}
    COMMAND ${DIRECTX_DXC_TOOL} -nologo -WX -Wno-ignored-attributes -T ${profile} -E main -Fo ${heap_shader_dir}/${header}.dxil ${input}
    COMMAND ${DIRECTX_DXC_TOOL} -nologo -WX -spirv -T ${profile} -E main -Fo ${heap_shader_dir}/${header}.spv ${input}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${heap_shader_dir}/${header}.dxil -DOUTPUT=${heap_shader_dir}/${header}_dxil.h -DSYMBOL=${symbol}Dxil -P ${embed}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${heap_shader_dir}/${header}.spv -DOUTPUT=${heap_shader_dir}/${header}_spirv.h -DSYMBOL=${symbol}Spirv -P ${embed}
    DEPENDS ${input} ${embed}
    COMMENT "Compiling shader ${file}.hlsl"
    VERBATIM)
  list(APPEND heap_shader_headers ${heap_shader_dir}/${header}_dxil.h ${heap_shader_dir}/${header}_spirv.h)
endforeach()
poligon_add_render_test(descriptor_heap_test)
target_sources(descriptor_heap_test PRIVATE ${heap_shader_headers})
target_include_directories(descriptor_heap_test PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(descriptor_heap_test PRIVATE SDL3::SDL3)
# More material changes in a frame than a sampler heap holds, through the renderer.
poligon_add_render_test(many_materials_test)

# A game's render passes (docs/en/shaders.md, Level 3), built by poligon_shader_tool like a game's.
poligon_add_render_test(render_pass_test ${CMAKE_BINARY_DIR}/bin/shaders)
foreach(pass mark swap count ramp show mesh)
  poligon_add_render_pass_shader(render_pass_test NAME pass_${pass} SOURCE shaders/pass_${pass}.pass.hlsl)
endforeach()
add_test(NAME shader_tool_reports_pass
         COMMAND poligon_shader_tool pass ${CMAKE_CURRENT_SOURCE_DIR}/shaders/broken_pass.pass.hlsl
                 ${CMAKE_BINARY_DIR}/test_output/broken_pass.pshader --name broken_pass
                 --library ${POLIGON_SHADER_LIBRARY_DIR} --internal ${POLIGON_SHADER_INTERNAL_DIR}
                 --work ${CMAKE_BINARY_DIR}/test_output/broken_pass)
set_tests_properties(shader_tool_reports_pass PROPERTIES LABELS render PASS_REGULAR_EXPRESSION "broken_pass[.]pass[.]hlsl: storage textures .* are for compute passes")
