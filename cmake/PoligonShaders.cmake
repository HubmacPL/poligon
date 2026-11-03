# Building a game's shaders (docs/en/shaders.md, Build). Shaders are compiled only when the game
# is built, by poligon_shader_tool (DXC to DXIL and SPIR-V); a game ships the packages.
#
#   poligon_add_material_shader(TARGET NAME name SOURCE file.material.hlsl [OUTPUT_DIRECTORY dir])
#   poligon_add_render_pass_shader(TARGET NAME name SOURCE file.pass.hlsl [OUTPUT_DIRECTORY dir])
#
# builds SOURCE into `dir/name.pshader` (default: a `shaders` folder in the folder programs are
# built into, CMAKE_RUNTIME_OUTPUT_DIRECTORY, else the current binary folder) before TARGET is
# built. The folder is in the property POLIGON_SHADER_DIRECTORY of TARGET. Any file the shader
# includes is followed: changing it builds the package again. A shader that does not compile
# stops the build with DXC's message, which names the shader's own file and line.
#
# Needs: the target poligon_shader_tool (built with the engine from source, or imported by
# find_package(poligon) from poligon-dev) and the variables POLIGON_SHADER_LIBRARY_DIR (the
# folder holding poligon/*.hlsli) and POLIGON_SHADER_INTERNAL_DIR (the engine's private shader
# files), which the engine sets. With poligon-dev also POLIGON_DXC_DIR, a folder holding DXC's
# dxcompiler.dll and dxil.dll (the package has none; built from source, the tool has its own).

function(_poligon_add_shader_package mode function_name target)
  cmake_parse_arguments(ARG "" "NAME;SOURCE;OUTPUT_DIRECTORY" "" ${ARGN})
  if(NOT ARG_NAME OR NOT ARG_SOURCE)
    message(FATAL_ERROR "${function_name}(${target} NAME name SOURCE file) needs NAME and SOURCE")
  endif()
  if(NOT TARGET poligon_shader_tool OR NOT POLIGON_SHADER_LIBRARY_DIR OR NOT POLIGON_SHADER_INTERNAL_DIR)
    message(FATAL_ERROR "${function_name}: the engine (poligon_shader_tool and its shader folders) is not here")
  endif()
  get_target_property(tool_is_imported poligon_shader_tool IMPORTED)
  set(dxc_option)
  if(POLIGON_DXC_DIR)
    if(NOT EXISTS "${POLIGON_DXC_DIR}/dxcompiler.dll" OR NOT EXISTS "${POLIGON_DXC_DIR}/dxil.dll")
      message(FATAL_ERROR "${function_name}: POLIGON_DXC_DIR (${POLIGON_DXC_DIR}) holds no dxcompiler.dll and dxil.dll")
    endif()
    set(dxc_option --dxc ${POLIGON_DXC_DIR})
  elseif(tool_is_imported)
    message(FATAL_ERROR "${function_name}: set POLIGON_DXC_DIR to a folder with DXC's dxcompiler.dll and dxil.dll "
                        "(vcpkg's tools/directx-dxc, or bin/x64 of a DXC release); the poligon-dev package has no DXC")
  endif()
  get_filename_component(source ${ARG_SOURCE} ABSOLUTE)
  if(ARG_OUTPUT_DIRECTORY)
    set(output_dir ${ARG_OUTPUT_DIRECTORY})
  elseif(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(output_dir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders)
  else()
    set(output_dir ${CMAKE_CURRENT_BINARY_DIR}/shaders)
  endif()
  set(package ${output_dir}/${ARG_NAME}.pshader)
  set(work ${CMAKE_CURRENT_BINARY_DIR}/poligon_shaders/${ARG_NAME})
  add_custom_command(
    OUTPUT ${package}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${output_dir} ${work}
    COMMAND $<TARGET_FILE:poligon_shader_tool> ${mode} ${source} ${package} --name ${ARG_NAME}
            --library ${POLIGON_SHADER_LIBRARY_DIR} --internal ${POLIGON_SHADER_INTERNAL_DIR}
            --work ${work} --depfile ${work}/${ARG_NAME}.d ${dxc_option}
    DEPENDS ${source} poligon_shader_tool
    DEPFILE ${work}/${ARG_NAME}.d
    COMMENT "Building ${mode} shader ${ARG_NAME}"
    VERBATIM)
  set(shader_target ${target}_shader_${ARG_NAME})
  add_custom_target(${shader_target} DEPENDS ${package})
  add_dependencies(${target} ${shader_target})
  set_property(TARGET ${target} PROPERTY POLIGON_SHADER_DIRECTORY ${output_dir})
endfunction()

function(poligon_add_material_shader target)
  _poligon_add_shader_package(material poligon_add_material_shader ${target} ${ARGN})
endfunction()

function(poligon_add_render_pass_shader target)
  _poligon_add_shader_package(pass poligon_add_render_pass_shader ${target} ${ARGN})
endfunction()
