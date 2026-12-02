# One small runnable example per engine feature, in a folder per engine area (as in
# engine/src): examples/<area>/<name>/main.cpp. Every example is also a test: it is built
# and run on each check, so examples cannot silently rot. Arguments after the name are
# passed to the example when it runs as a test.
function(poligon_add_example name)
  add_executable(example_${name} ${name}/main.cpp)
  target_link_libraries(example_${name} PRIVATE poligon_engine poligon_build_options)
  add_test(NAME example_${name} COMMAND example_${name} ${ARGN})
endfunction()

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/test_output)

# Each area's examples carry its name as a label, as tests do.
foreach(area core ecs render animation physics audio assets world debug ui scene editor)
  add_subdirectory(${area})
  set_property(DIRECTORY ${area} PROPERTY LABELS ${area})
endforeach()
