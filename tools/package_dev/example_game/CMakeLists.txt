# A game on the poligon-dev package: no Poligon source, no vcpkg. tools\package_dev.ps1 builds and
# runs this in all three of the package's configurations.
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=<the package's folder>
#         -DPOLIGON_DXC_DIR=<DXC's folder: dxcompiler.dll and dxil.dll>
# RelWithDebInfo for optimized code; RelWithDebInfo with -DPOLIGON_ASAN=ON for AddressSanitizer.
cmake_minimum_required(VERSION 3.28)
project(example_game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

find_package(poligon 0.1 CONFIG REQUIRED)

# The game side of the engine, as a released game links it.
add_executable(example_game main.cpp)
target_link_libraries(example_game PRIVATE poligon_runtime poligon_build_options)
poligon_copy_runtime(example_game)
# The game's own shaders, built now into bin/shaders by the package's shader tool, with DXC from
# POLIGON_DXC_DIR (the folder holding dxcompiler.dll and dxil.dll; the package has no DXC).
poligon_add_material_shader(example_game NAME tint SOURCE tint.material.hlsl)
poligon_add_render_pass_shader(example_game NAME frame SOURCE frame.pass.hlsl)

# A tool of the game's own, with the engine's tool side (cooking, model files).
add_executable(example_tool tool.cpp)
target_link_libraries(example_tool PRIVATE poligon_engine poligon_build_options)
poligon_copy_runtime(example_tool)

# The engine's tools are programs CMake knows: the package's own copy runs at build time.
add_custom_target(example_check ALL
  COMMAND image_compare ${CMAKE_BINARY_DIR}/example_game.png ${CMAKE_BINARY_DIR}/example_game.png
  DEPENDS example_game
  COMMENT "Comparing the picture with itself through the package's image_compare")
add_custom_command(TARGET example_game POST_BUILD
  COMMAND example_game ${CMAKE_BINARY_DIR}/example_game.png ${CMAKE_BINARY_DIR}/bin/shaders
  COMMENT "Running the game headless")
