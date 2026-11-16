poligon_add_example(renderer ${CMAKE_BINARY_DIR}/test_output/example_renderer.png)
poligon_add_example(window_mode ${CMAKE_BINARY_DIR}/test_output/example_window_mode.png)
poligon_add_example(environment ${CMAKE_BINARY_DIR}/test_output/example_environment.png)
poligon_add_example(texture ${CMAKE_BINARY_DIR}/test_output)
poligon_add_example(clouds ${CMAKE_BINARY_DIR}/test_output/example_clouds.png)
poligon_add_example(impostor ${CMAKE_BINARY_DIR}/test_output/example_impostor.png)
poligon_add_example(temporal_aa ${CMAKE_BINARY_DIR}/test_output/example_temporal_aa.png)
poligon_add_example(graphics_quality ${CMAKE_BINARY_DIR}/test_output/example_graphics_quality.png medium)
poligon_add_example(emissive ${CMAKE_BINARY_DIR}/test_output/example_emissive.png)
poligon_add_example(mesh_lod ${CMAKE_BINARY_DIR}/test_output/example_mesh_lod.png)
poligon_add_example(hud ${CMAKE_BINARY_DIR}/test_output/example_hud.png)
poligon_add_example(decals ${CMAKE_BINARY_DIR}/test_output/example_decals.png)
poligon_add_example(render_target ${CMAKE_BINARY_DIR}/test_output/example_render_target.png)
poligon_add_example(glass ${CMAKE_BINARY_DIR}/test_output/example_glass.png)
poligon_add_example(time_of_day ${CMAKE_BINARY_DIR}/test_output/example_time_of_day.png)
poligon_add_example(lights ${CMAKE_BINARY_DIR}/test_output/example_lights.png)
poligon_add_example(occlusion_map ${CMAKE_BINARY_DIR}/test_output/example_occlusion_map.png)
poligon_add_example(sky_brightness ${CMAKE_BINARY_DIR}/test_output/example_sky_brightness.png)
poligon_add_example(sea_horizon ${CMAKE_BINARY_DIR}/test_output/example_sea_horizon.png)
# A game's material shader (docs/en/shaders.md), built at build time like a game's.
poligon_add_example(material_shader ${CMAKE_BINARY_DIR}/test_output/example_material_shader.png
                    ${CMAKE_BINARY_DIR}/bin/shaders/example_leaves.pshader)
poligon_add_material_shader(example_material_shader NAME example_leaves SOURCE material_shader/leaves.material.hlsl)
# A game's render pass (docs/en/shaders.md, Level 3), built at build time like a game's.
poligon_add_example(custom_pass ${CMAKE_BINARY_DIR}/test_output/example_custom_pass.png
                    ${CMAKE_BINARY_DIR}/bin/shaders/example_pulse.pshader)
poligon_add_render_pass_shader(example_custom_pass NAME example_pulse SOURCE custom_pass/pulse.pass.hlsl)
# Shadows focused ahead of the camera: trunks behind it cast none at 0.6.
poligon_add_example(shadow_focus ${CMAKE_BINARY_DIR}/test_output/example_shadow_focus.png)
# The sun's highlight color and a game's shader with ambient light from two given colors.
poligon_add_example(sun_light ${CMAKE_BINARY_DIR}/test_output/example_sun_light.png
                    ${CMAKE_BINARY_DIR}/bin/shaders/example_hemisphere.pshader)
poligon_add_material_shader(example_sun_light NAME example_hemisphere SOURCE sun_light/hemisphere.material.hlsl)
# A game's own final grade of the picture before tone mapping, reading "bloom" and "exposure".
poligon_add_example(final_pass ${CMAKE_BINARY_DIR}/test_output/example_final_pass.png
                    ${CMAKE_BINARY_DIR}/bin/shaders/example_grade.pshader)
poligon_add_render_pass_shader(example_final_pass NAME example_grade SOURCE final_pass/grade.pass.hlsl)
# Contrast adaptive sharpening after tone mapping: the detail TAA softens, given back.
poligon_add_example(adaptive_sharpen ${CMAKE_BINARY_DIR}/test_output/example_adaptive_sharpen.png)
# A first-person weapon as a view model: in front of a trunk, the same at a scope's angle.
poligon_add_example(view_model ${CMAKE_BINARY_DIR}/test_output/example_view_model.png)
