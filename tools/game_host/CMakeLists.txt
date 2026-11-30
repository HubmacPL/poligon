# Runs a game's module in a program of its own (docs/en/project.md).
find_package(glm CONFIG REQUIRED)
find_package(flecs CONFIG REQUIRED)
add_executable(poligon_game_host main.cpp)
target_link_libraries(poligon_game_host PRIVATE poligon_dev poligon_build_options)
