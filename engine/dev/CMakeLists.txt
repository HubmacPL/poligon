# poligon_dev.dll: the whole engine as one DLL, made of the very objects of its static libraries, for
# development builds only. The editor and game_host run on it and load games' modules (DLLs of a game's
# code alone) that use the same one engine (docs/en/project.md). A released game links the static
# libraries and has nothing of this.
set(areas core ecs render animation animation_build physics audio assets assets_cook world world_build debug ui scene editor)
set(objects)
set(object_dependencies)
set(thirdparty)
foreach(area ${areas})
  list(APPEND objects $<TARGET_OBJECTS:poligon_${area}>)
  list(APPEND object_dependencies poligon_${area} $<TARGET_OBJECTS:poligon_${area}>)
  # The third-party libraries of the areas, as their CMake files link them.
  get_target_property(libraries poligon_${area} LINK_LIBRARIES)
  foreach(library ${libraries})
    if(NOT library MATCHES "poligon_")
      list(APPEND thirdparty ${library})
    endif()
  endforeach()
endforeach()
list(REMOVE_DUPLICATES thirdparty)
# Imported targets are known in the folder that found them only.
foreach(package SDL3 SDL3_mixer flecs glm assimp imgui imguizmo ozz-animation Jolt recastnavigation RmlUi)
  find_package(${package} CONFIG REQUIRED)
endforeach()

# What it exports: the functions of namespace poligon, Dear ImGui's and ImGuizmo's (make_def.ps1).
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/engine_objects.txt CONTENT "$<JOIN:${objects},\n>\n")
set(def ${CMAKE_CURRENT_BINARY_DIR}/poligon_dev.def)
add_custom_command(OUTPUT ${def}
  COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_SOURCE_DIR}/make_def.ps1
          -Cmake ${CMAKE_COMMAND} -Objects ${CMAKE_CURRENT_BINARY_DIR}/engine_objects.txt
          -ImGui $<TARGET_FILE:imgui::imgui> -ImGuizmo $<TARGET_FILE:imguizmo::imguizmo>
          -Work ${CMAKE_CURRENT_BINARY_DIR}/def_work -Output ${def}
  DEPENDS ${object_dependencies} make_def.ps1
  COMMENT "Listing what poligon_dev.dll exports"
  COMMAND_EXPAND_LISTS VERBATIM)
add_custom_target(poligon_dev_def DEPENDS ${def})

file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/empty.cpp CONTENT "// CMake wants one source besides the objects.\n")
add_library(poligon_dev SHARED ${objects} ${CMAKE_CURRENT_BINARY_DIR}/empty.cpp)
add_dependencies(poligon_dev poligon_dev_def)
set_target_properties(poligon_dev PROPERTIES LINK_DEPENDS ${def})
# The names of the .def pull in what they need of the static Dear ImGui and ImGuizmo.
target_link_options(poligon_dev PRIVATE /DEF:${def})
target_link_libraries(poligon_dev PRIVATE ${thirdparty})
# What a program on it needs to compile: as poligon_core, poligon_ecs and poligon_render give it.
target_include_directories(poligon_dev INTERFACE $<BUILD_INTERFACE:${POLIGON_INCLUDE_DIR}> $<INSTALL_INTERFACE:include>)
target_compile_definitions(poligon_dev INTERFACE GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_CTOR_INIT GLM_FORCE_XYZW_ONLY)
target_link_libraries(poligon_dev INTERFACE glm::glm flecs::flecs)
