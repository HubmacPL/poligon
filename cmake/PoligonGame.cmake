# poligon_add_game(NAME SOURCES files... [MAIN file] [INCLUDE folder] [PROJECT file])
#
# A game built two ways from the same objects (docs/en/project.md):
#   NAME.exe         the game's program, the engine linked into it: what is released. MAIN holds main().
#   NAME_module.dll  the game's code alone (poligon/scene/game_module.h), on the engine's DLL: what the
#                    editor loads and exchanges while it runs. Only where that DLL is (a build folder of
#                    Poligon, or the optimized builds of the poligon-dev package).
#
# The program gets the title, version, company and icon of its project file (PROJECT, or NAME.poligon beside
# the CMakeLists.txt when it is there).
#
# Used by games through find_package(poligon) and by Poligon's own examples.
set(POLIGON_GAME_TEST_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/PoligonGameTest.cmake)

function(poligon_add_game name)
  cmake_parse_arguments(game "" "MAIN;INCLUDE;PROJECT" "SOURCES" ${ARGN})
  add_library(${name}_code OBJECT ${game_SOURCES})
  target_link_libraries(${name}_code PUBLIC poligon_scene)
  if(game_INCLUDE)
    target_include_directories(${name}_code PUBLIC ${game_INCLUDE})
  endif()

  add_executable(${name} ${game_MAIN} $<TARGET_OBJECTS:${name}_code>)
  target_link_libraries(${name} PRIVATE ${name}_code)
  # compile_commands.json in the build folder: how text editors find the headers.
  set_target_properties(${name}_code ${name} PROPERTIES EXPORT_COMPILE_COMMANDS ON)
  if(NOT game_PROJECT)
    set(game_PROJECT ${CMAKE_CURRENT_SOURCE_DIR}/${name}.poligon)
  endif()
  if(EXISTS ${game_PROJECT})
    poligon_program_resources(${name} ${game_PROJECT})
  endif()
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

# poligon_add_game_tests(NAME [TICKS n] [PROJECT file] [EXPECTED folder])
#
# The game's tests in CTest (docs/en/project.md, A game's tests), what "poligon upgrade" runs:
#   NAME_level_LEVEL     every levels/*.level played without a window for TICKS ticks (120)
#   NAME_replay_FILE     every tests/recordings/*.txt replayed on the start level, as long as it lasts
# each to the state hash saved in EXPECTED (tests/expected) as TEST.BUILD_TYPE.hash: the debug and the
# optimized builds of flecs make different entity numbers. A test without a saved value saves it and passes.
# What each came to is written into BUILD/poligon_tests/TEST.txt. The target NAME_update_expected plays them
# all and saves what they come to now, when a change of the state is meant.
function(poligon_add_game_tests name)
  cmake_parse_arguments(tests "" "TICKS;PROJECT;EXPECTED" "" ${ARGN})
  if(NOT tests_TICKS)
    set(tests_TICKS 120)
  endif()
  if(NOT tests_PROJECT)
    set(tests_PROJECT ${CMAKE_CURRENT_SOURCE_DIR}/${name}.poligon)
  endif()
  if(NOT tests_EXPECTED)
    set(tests_EXPECTED ${CMAKE_CURRENT_SOURCE_DIR}/tests/expected)
  endif()
  file(GLOB levels CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/levels/*.level)
  list(FILTER levels EXCLUDE REGEX "\\.play\\.level$")
  file(GLOB recordings CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/*.txt)
  set(cases "")
  foreach(level ${levels})
    get_filename_component(stem ${level} NAME_WE)
    list(APPEND cases "level_${stem}|--headless|--ticks|${tests_TICKS}|--project|${tests_PROJECT}|--level|${level}")
  endforeach()
  foreach(recording ${recordings})
    get_filename_component(stem ${recording} NAME_WE)
    list(APPEND cases "replay_${stem}|--headless|--replay|${recording}|--project|${tests_PROJECT}")
  endforeach()
  set(update "")
  foreach(case ${cases})
    string(FIND "${case}" "|" bar)
    string(SUBSTRING "${case}" 0 ${bar} test)
    math(EXPR bar "${bar} + 1")
    string(SUBSTRING "${case}" ${bar} -1 arguments)
    set(command ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:${name}> "-DARGUMENTS=${arguments}"
        "-DEXPECTED=${tests_EXPECTED}/${test}.${CMAKE_BUILD_TYPE}.hash" "-DMEASURED=${CMAKE_BINARY_DIR}/poligon_tests/${name}_${test}.txt"
        "-DUPDATE_COMMAND=cmake --build ${CMAKE_BINARY_DIR} --target ${name}_update_expected")
    add_test(NAME ${name}_${test} COMMAND ${command} -P ${POLIGON_GAME_TEST_SCRIPT})
    list(APPEND update COMMAND ${command} -DUPDATE=ON -P ${POLIGON_GAME_TEST_SCRIPT})
  endforeach()
  if(update)
    add_custom_target(${name}_update_expected ${update} DEPENDS ${name} VERBATIM)
  endif()
endfunction()

# What Windows shows of a program: its version, title and icon, from the project file's lines.
function(poligon_program_resources name project_file)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${project_file})
  file(READ ${project_file} text)
  set(title ${name})
  set(version 0.1.0)
  set(company "")
  set(icon "")
  foreach(word title version company icon)
    if(text MATCHES "(^|\n)[ \t]*${word}[ \t]+([^\r\n]+)")
      string(STRIP "${CMAKE_MATCH_2}" ${word})
      string(REPLACE "\\" "\\\\" ${word} "${${word}}")
      string(REPLACE "\"" "\"\"" ${word} "${${word}}")
    endif()
  endforeach()
  string(REPLACE "." ";" numbers "${version}")
  list(APPEND numbers 0 0 0)
  list(SUBLIST numbers 0 4 numbers)
  list(JOIN numbers "," numbers)
  set(icon_line "")
  if(icon)
    get_filename_component(project_folder ${project_file} DIRECTORY)
    get_filename_component(icon ${icon} ABSOLUTE BASE_DIR ${project_folder})
    if(NOT EXISTS ${icon})
      message(FATAL_ERROR "${project_file}: there is no icon ${icon}")
    endif()
    set(icon_line "1 ICON \"${icon}\"")
  endif()
  set(resources ${CMAKE_CURRENT_BINARY_DIR}/${name}.rc)
  file(CONFIGURE OUTPUT ${resources} @ONLY CONTENT [[#pragma code_page(65001)
#include <winver.h>
@icon_line@
1 VERSIONINFO
FILEVERSION @numbers@
PRODUCTVERSION @numbers@
FILEOS VOS_NT_WINDOWS32
FILETYPE VFT_APP
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "ProductName", "@title@"
      VALUE "FileDescription", "@title@"
      VALUE "CompanyName", "@company@"
      VALUE "ProductVersion", "@version@"
      VALUE "FileVersion", "@version@"
      VALUE "OriginalFilename", "@name@.exe"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
]])
  # Objects of their own, without the game's compile options, which the resource compiler does not know.
  add_library(${name}_resources OBJECT ${resources})
  set_target_properties(${name}_resources PROPERTIES COMPILE_OPTIONS "" LINKER_LANGUAGE CXX)
  if(icon)
    set_source_files_properties(${resources} PROPERTIES OBJECT_DEPENDS ${icon})
  endif()
  target_sources(${name} PRIVATE $<TARGET_OBJECTS:${name}_resources>)
endfunction()
