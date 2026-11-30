# poligon_add_game(NAME SOURCES files... [MAIN file] [INCLUDE folder])
#
# A game built two ways from the same objects (docs/en/project.md):
#   NAME.exe         the game's program, the engine linked into it: what is released. MAIN holds main().
#   NAME_module.dll  the game's code alone (poligon/scene/game_module.h), on the engine's DLL: what the
#                    editor loads and exchanges while it runs. Only where that DLL is (a build folder of
#                    Poligon, or the optimized builds of the poligon-dev package).
#
# Used by games through find_package(poligon) and by Poligon's own examples.
function(poligon_add_game name)
  cmake_parse_arguments(game "" "MAIN;INCLUDE" "SOURCES" ${ARGN})
  add_library(${name}_code OBJECT ${game_SOURCES})
  target_link_libraries(${name}_code PUBLIC poligon_scene)
  if(game_INCLUDE)
    target_include_directories(${name}_code PUBLIC ${game_INCLUDE})
  endif()

  add_executable(${name} ${game_MAIN} $<TARGET_OBJECTS:${name}_code>)
  target_link_libraries(${name} PRIVATE ${name}_code)
  if(COMMAND poligon_copy_runtime)
    poligon_copy_runtime(${name})
  endif()

  if(TARGET poligon_dev AND (NOT POLIGON_DEV_CONFIGURATION OR CMAKE_BUILD_TYPE STREQUAL POLIGON_DEV_CONFIGURATION))
    if(NOT TARGET flecs::flecs)  # known in the folder that found it only
      find_package(flecs CONFIG REQUIRED)
    endif()
    # The objects only: not the static libraries poligon_scene would bring.
    add_library(${name}_module SHARED $<TARGET_OBJECTS:${name}_code>)
    # Linked anew with every new engine, also when it exports the same: an older module is refused.
    set_target_properties(${name}_module PROPERTIES LINKER_LANGUAGE CXX LINK_DEPENDS $<TARGET_FILE:poligon_dev>)
    target_link_libraries(${name}_module PRIVATE poligon_dev flecs::flecs)
    # Only the .pdb's name in the DLL: a copy that is loaded takes the copy of the .pdb beside it.
    target_link_options(${name}_module PRIVATE /PDBALTPATH:%_PDB%)
  endif()
endfunction()
