# Editor: the level editor's document (operations that can be undone) and its windows (Dear
# ImGui, ImGuizmo). Tool side: a released game does not link it.
find_package(imguizmo CONFIG REQUIRED)
find_package(RmlUi CONFIG REQUIRED)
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
  editor_materials.cpp
  editor_play.cpp
  editor_brush.cpp
  editor_water.cpp
  editor_look.cpp
  editor_assets.cpp
  editor_files.cpp
  editor_input.cpp
  editor_game_tools.cpp
  editor_ui.cpp
  shader_builder.cpp
  run_program.cpp
  release.cpp
  icon_file.cpp
  editor_release.cpp
  thumbnails.cpp
  scene_marks.cpp
  outline.cpp
  level_check.cpp
  editor_camera.cpp
  editor_land.cpp
  project_template.cpp
  engine_versions.cpp
  upgrade.cpp
)
target_link_libraries(poligon_editor PUBLIC poligon_scene poligon_debug poligon_world_build)
# advapi32 (Windows): who may open the local connection.
# RmlUi's debugger (its font, Courier Prime, under the SIL Open Font License) for the preview: the editor's
# alone, so a released game, which does not link the editor, has neither.
target_link_libraries(poligon_editor PRIVATE poligon_build_options poligon_assets_cook imguizmo::imguizmo SDL3::SDL3 advapi32 RmlUi::Debugger)

# The editor's own render passes, built as a game's are (docs/en/shaders.md) and embedded.
function(poligon_editor_pass name symbol)
  set(input ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${name}.pass.hlsl)
  set(output_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/poligon_editor_shaders)
  add_custom_command(
    OUTPUT ${output_dir}/${name}.pshader ${output_dir}/${name}_package.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${output_dir}
    COMMAND $<TARGET_FILE:poligon_shader_tool> pass ${input} ${output_dir}/${name}.pshader --name ${name}
            --library ${POLIGON_SHADER_LIBRARY_DIR} --internal ${POLIGON_SHADER_INTERNAL_DIR}
            --work ${output_dir}/${name}_variants --depfile ${output_dir}/${name}.d
    COMMAND ${CMAKE_COMMAND} -DINPUT=${output_dir}/${name}.pshader -DOUTPUT=${output_dir}/${name}_package.h -DSYMBOL=${symbol} -P ${POLIGON_CMAKE_DIR}/EmbedBinary.cmake
    DEPENDS ${input} ${POLIGON_CMAKE_DIR}/EmbedBinary.cmake poligon_shader_tool
    DEPFILE ${output_dir}/${name}.d
    COMMENT "Building render pass shader ${name}"
    VERBATIM)
  target_sources(poligon_editor PRIVATE ${output_dir}/${name}_package.h)
  target_include_directories(poligon_editor PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
endfunction()
poligon_editor_pass(outline_mask kOutlineMaskPackage)
poligon_editor_pass(outline kOutlinePackage)
