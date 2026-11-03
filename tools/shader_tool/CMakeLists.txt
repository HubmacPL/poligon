# poligon_shader_tool: builds shader packages (.pshader) from material shaders, the engine's
# own and a game's (docs/en/shaders.md). It runs at build time only and is built before the
# engine, whose shaders go through it. It loads DXC's library (dxcompiler.dll, NCSA, a build
# tool), which signs what it compiles itself: Microsoft's dxil.dll is not used. It is copied next
# to the program, in a folder of its own, so that it never lands among a game's programs and DLLs
# in bin/, and poligon-dev carries it in tools/.
find_package(directx-dxc CONFIG REQUIRED)

add_executable(poligon_shader_tool
  main.cpp
  dxc_compiler.cpp
  spirv_reader.cpp
  # The package format, shared with the renderer that reads it.
  ${CMAKE_CURRENT_SOURCE_DIR}/../../engine/src/render/resources/shader_package.cpp
)
target_include_directories(poligon_shader_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../engine/include)
target_link_libraries(poligon_shader_tool PRIVATE poligon_build_options Microsoft::DirectXShaderCompiler)
set_target_properties(poligon_shader_tool PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/shader_tool)

get_filename_component(poligon_dxc_dir "${DIRECTX_DXC_TOOL}" DIRECTORY)
add_custom_command(TARGET poligon_shader_tool POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${poligon_dxc_dir}/dxcompiler.dll
          $<TARGET_FILE_DIR:poligon_shader_tool>
  VERBATIM)
