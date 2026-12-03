cmake_minimum_required(VERSION 3.28)

# The engine's version: here and nowhere else (docs/en/project.md, Engine versions). The code
# (poligon/core/version.h), the package's folder and poligon-version.txt take it from here.
project(poligon VERSION 0.2.0 LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Poligon supports only MSVC (Visual Studio 2022) targeting x64.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++20 modules in this project; skipping the scan keeps builds faster and logs shorter.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# All programs and DLLs land in one directory: build/<preset>/bin.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# What is built besides the engine. On by default when Poligon is the project being built,
# off when a game adds it with add_subdirectory (then only the engine's libraries are made).
option(POLIGON_BUILD_TESTS "Build and register Poligon's tests" ${PROJECT_IS_TOP_LEVEL})
option(POLIGON_BUILD_EXAMPLES "Build and register Poligon's examples" ${PROJECT_IS_TOP_LEVEL})
option(POLIGON_BUILD_TOOLS "Build Poligon's tools (model_viewer, forest_scene, asset_cooker...)" ${PROJECT_IS_TOP_LEVEL})
option(POLIGON_BUILD_TOY "Build the toy game and its tests" ${PROJECT_IS_TOP_LEVEL})
option(POLIGON_ASAN "Build everything with AddressSanitizer" OFF)
option(POLIGON_ANALYZE "Run MSVC static analysis (/analyze) on Poligon targets" OFF)
option(POLIGON_BUILD_DEV_DLL "Build the engine as a DLL too, for the editor and games' modules (docs/en/project.md)" ${PROJECT_IS_TOP_LEVEL})
option(POLIGON_INSTALL "Add the install rules of the poligon-dev package" OFF)

include(cmake/PoligonBuildOptions.cmake)
include(cmake/PoligonShaders.cmake)
include(cmake/PoligonGame.cmake)

if(POLIGON_BUILD_TESTS OR POLIGON_BUILD_EXAMPLES OR POLIGON_BUILD_TOY)
  enable_testing()
endif()

# Builds the shader packages of the engine and of games (docs/en/shaders.md); before the engine,
# whose own shaders go through it.
add_subdirectory(tools/shader_tool)
# Dependency direction: game -> engine. The engine must never include game code.
add_subdirectory(engine)
# Analysis has nothing to run, and compiles the same objects either way.
if(POLIGON_BUILD_DEV_DLL AND NOT POLIGON_ANALYZE)
  add_subdirectory(engine/dev)
endif()
# The image and state comparers are what the tests and the toy's checks run.
if(POLIGON_BUILD_TOOLS OR POLIGON_BUILD_TESTS OR POLIGON_BUILD_TOY)
  add_subdirectory(tools/image_compare)
  add_subdirectory(tools/state_compare)
endif()
if(POLIGON_BUILD_TOY)
  add_subdirectory(game)
endif()
if(POLIGON_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
if(POLIGON_BUILD_TOOLS)
  add_subdirectory(tools/model_viewer)
  add_subdirectory(tools/image_tool)
  add_subdirectory(tools/forest_scene)
  add_subdirectory(tools/terrain_tool)
  add_subdirectory(tools/impostor_baker)
  add_subdirectory(tools/asset_cooker)
  add_subdirectory(tools/editor)
  if(TARGET poligon_dev)
    add_subdirectory(tools/game_host)
  endif()
  add_subdirectory(tools/project_tool)
endif()
if(POLIGON_BUILD_TESTS)
  add_subdirectory(tests)
endif()
# The build folder as a package for games on this machine (find_package(poligon) with
# CMAKE_PREFIX_PATH = build/dev): docs/en/project.md.
if(PROJECT_IS_TOP_LEVEL AND POLIGON_BUILD_TOOLS AND NOT POLIGON_INSTALL AND NOT POLIGON_ASAN AND NOT POLIGON_ANALYZE)
  export(TARGETS poligon_build_options poligon_core poligon_ecs poligon_render poligon_animation poligon_animation_build
                 poligon_physics poligon_audio poligon_assets poligon_assets_cook poligon_world poligon_world_build poligon_debug poligon_ui poligon_scene
                 poligon_editor poligon_runtime poligon_engine poligon_dev asset_cooker image_compare state_compare poligon_shader_tool
         FILE ${CMAKE_BINARY_DIR}/cmake/poligonTargets.cmake)
  configure_file(cmake/poligonBuildTreeConfig.cmake.in ${CMAKE_BINARY_DIR}/cmake/poligonConfig.cmake @ONLY)
  # The license texts a game's release carries, as in the poligon-dev package.
  file(COPY LICENSE THIRD_PARTY_LICENSES.md DESTINATION ${CMAKE_BINARY_DIR})
  if(NOT EXISTS ${CMAKE_BINARY_DIR}/licenses OR vcpkg.json IS_NEWER_THAN ${CMAKE_BINARY_DIR}/licenses)
    execute_process(COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                            -Command ". tools/package_licenses.ps1; Copy-LicenseTexts '${CMAKE_BINARY_DIR}/licenses'"
                    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} COMMAND_ERROR_IS_FATAL ANY)
    file(TOUCH ${CMAKE_BINARY_DIR}/licenses)
  endif()
  include(CMakePackageConfigHelpers)
  # Which version a game is on is said by its project file (the line "engine"), not by find_package.
  write_basic_package_version_file(${CMAKE_BINARY_DIR}/cmake/poligonConfigVersion.cmake COMPATIBILITY AnyNewerVersion)
endif()
# What version a folder of Poligon is, for the tools that look at it (a build folder or a package).
if(PROJECT_IS_TOP_LEVEL)
  file(WRITE ${CMAKE_BINARY_DIR}/poligon-version.txt "${PROJECT_VERSION}\n")
endif()
if(POLIGON_INSTALL)
  include(cmake/PoligonInstall.cmake)
endif()
