# Install rules of the poligon-dev package (tools\package_dev.ps1, on with POLIGON_INSTALL). Each of
# the three package presets installs into the same folder:
#   lib/debug, lib/release, lib/asan   the engine's libraries of that build
#   cmake/                             what find_package(poligon) reads; asan/ for the sanitized set
#   tools/                             the tools, from the release build only
#   shaders/internal/                  the engine's entry files for a game's shaders (with the
#                                      library in include/poligon/shaders and cmake/PoligonShaders.cmake)
# Debug and release share one export, with a file per configuration, as usual. AddressSanitizer
# is not a CMake configuration of its own (it is RelWithDebInfo too), so it has an export of its own.
include(CMakePackageConfigHelpers)

if(POLIGON_ASAN)
  set(poligon_kind asan)
  set(poligon_export_dir cmake/asan)
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(poligon_kind debug)
  set(poligon_export_dir cmake)
else()
  set(poligon_kind release)
  set(poligon_export_dir cmake)
endif()

install(TARGETS poligon_build_options poligon_core poligon_ecs poligon_render poligon_animation poligon_animation_build
                poligon_physics poligon_audio poligon_assets poligon_assets_cook poligon_world poligon_world_build poligon_debug poligon_ui poligon_scene poligon_editor poligon_runtime
                poligon_engine
        EXPORT poligonTargets
        ARCHIVE DESTINATION lib/${poligon_kind})
# Without a namespace: the targets have the same names as with add_subdirectory.
install(EXPORT poligonTargets DESTINATION ${poligon_export_dir})

if(poligon_kind STREQUAL "release")
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/engine/include/ DESTINATION include)
  install(TARGETS asset_cooker impostor_baker model_viewer image_tool terrain_tool image_compare state_compare
                  poligon_shader_tool editor poligon_tool poligon_game_host poligon_dev
          EXPORT poligonTools
          RUNTIME DESTINATION tools
          ARCHIVE DESTINATION lib/dev)
  # A game's shaders: DXC's compiler next to the shader tool, the private entry files the tool
  # includes, and the CMake functions.
  install(FILES $<TARGET_FILE_DIR:poligon_shader_tool>/dxcompiler.dll DESTINATION tools)
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/engine/src/render/shaders/internal/ DESTINATION shaders/internal)
  install(FILES ${PROJECT_SOURCE_DIR}/cmake/PoligonShaders.cmake ${PROJECT_SOURCE_DIR}/cmake/PoligonGame.cmake ${PROJECT_SOURCE_DIR}/cmake/PoligonGameTest.cmake
          DESTINATION cmake)
  install(EXPORT poligonTools DESTINATION cmake)
  write_basic_package_version_file(${CMAKE_BINARY_DIR}/poligonConfigVersion.cmake
                                   VERSION ${PROJECT_VERSION} COMPATIBILITY AnyNewerVersion)
  install(FILES ${CMAKE_SOURCE_DIR}/cmake/poligonConfig.cmake ${CMAKE_BINARY_DIR}/poligonConfigVersion.cmake DESTINATION cmake)
  install(FILES ${CMAKE_BINARY_DIR}/poligon-version.txt DESTINATION .)
endif()
