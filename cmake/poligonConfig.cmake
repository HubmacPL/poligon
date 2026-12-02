# find_package(poligon) for a game built on the poligon-dev package, which holds the engine and
# everything it links, so the game needs neither Poligon's source nor vcpkg. Gives the targets of
# add_subdirectory (poligon_runtime, poligon_engine, poligon_build_options), the tools as programs
# (asset_cooker, image_compare, poligon_shader_tool...), poligon_copy_runtime, and
# poligon_add_material_shader and poligon_add_render_pass_shader for the game's own shaders (with
# DXC's dxcompiler.dll from tools/, or from POLIGON_DXC_DIR when that is set).
#
# Debug uses lib/debug, every other configuration lib/release. With POLIGON_ASAN set before
# find_package, lib/asan, and everything of the game in this folder and below is sanitized too:
# sanitized and plain code must not be mixed. Docs: docs/en/building.md.
include(CMakeFindDependencyMacro)

get_filename_component(POLIGON_PACKAGE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(poligon_FOUND FALSE)
  set(poligon_NOT_FOUND_MESSAGE "the poligon-dev package holds MSVC x64 libraries only")
  return()
endif()

if(POLIGON_ASAN)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(poligon_FOUND FALSE)
    set(poligon_NOT_FOUND_MESSAGE "the sanitized libraries are RelWithDebInfo: they do not link into a Debug build")
    return()
  endif()
  add_compile_options(/fsanitize=address)
  add_link_options(/INCREMENTAL:NO)
endif()

# Without vcpkg's toolchain nothing else says which imported configuration fits; left alone, CMake
# may take a Debug library into an optimized program, with the wrong C++ runtime.
set(CMAKE_MAP_IMPORTED_CONFIG_RELEASE "Release;RelWithDebInfo;")
set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO "RelWithDebInfo;Release;")
set(CMAKE_MAP_IMPORTED_CONFIG_MINSIZEREL "MinSizeRel;Release;RelWithDebInfo;")

# Only the libraries of this package, whatever else the game has: the engine was built against
# these, and its SDL is an altered one (ports/sdl3). The prefix path is for what these find themselves.
list(PREPEND CMAKE_PREFIX_PATH "${POLIGON_PACKAGE_DIR}/deps")
find_dependency(SDL3 CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(glm CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(flecs CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(imgui CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(imguizmo CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(ozz-animation CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(Jolt CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(SDL3_mixer CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(assimp CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(recastnavigation CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
find_dependency(RmlUi CONFIG PATHS "${POLIGON_PACKAGE_DIR}/deps" NO_DEFAULT_PATH)
list(REMOVE_AT CMAKE_PREFIX_PATH 0)

if(POLIGON_ASAN)
  include("${CMAKE_CURRENT_LIST_DIR}/asan/poligonTargets.cmake")
else()
  include("${CMAKE_CURRENT_LIST_DIR}/poligonTargets.cmake")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/poligonTools.cmake")

# A game's shaders (docs/en/shaders.md): the library, the engine's entry files and DXC's folder.
set(POLIGON_SHADER_LIBRARY_DIR "${POLIGON_PACKAGE_DIR}/include/poligon/shaders")
set(POLIGON_SHADER_INTERNAL_DIR "${POLIGON_PACKAGE_DIR}/shaders/internal")
set(POLIGON_DXC_DIR "" CACHE PATH "A folder with another DXC's dxcompiler.dll for the game's shaders (empty: the package's own)")
include("${CMAKE_CURRENT_LIST_DIR}/PoligonShaders.cmake")
# Games' modules (poligon_add_game): for the package's editor, which is the optimized build.
set(POLIGON_DEV_CONFIGURATION RelWithDebInfo)
if(POLIGON_ASAN)
  set(POLIGON_DEV_CONFIGURATION none)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/PoligonGame.cmake")

# Copies the DLLs a program needs next to it, after it is built, for its configuration.
function(poligon_copy_runtime target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "$<IF:$<CONFIG:Debug>,${POLIGON_PACKAGE_DIR}/deps/debug/bin,${POLIGON_PACKAGE_DIR}/deps/bin>"
            "$<TARGET_FILE_DIR:${target}>"
    VERBATIM)
  if(POLIGON_ASAN)
    # From the compiler in use, as this DLL must match it.
    set(asan_runtime "$ENV{VCToolsInstallDir}bin/Hostx64/x64/clang_rt.asan_dynamic-x86_64.dll")
    if(NOT EXISTS "${asan_runtime}")
      message(FATAL_ERROR "AddressSanitizer runtime DLL not found: run CMake from the Visual Studio environment")
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${asan_runtime}" "$<TARGET_FILE_DIR:${target}>"
      VERBATIM)
  endif()
endfunction()
