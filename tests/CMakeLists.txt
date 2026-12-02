# Tests, in a folder per engine area (as in engine/src): tests/<area>/<name>.cpp, each area
# with its own CMakeLists.txt. tests/test_support.h is shared by all of them.
include_directories(${CMAKE_CURRENT_SOURCE_DIR})
find_package(Stb REQUIRED)

# A test from <name>.cpp in the calling folder; passes when the program returns 0.
function(poligon_add_test name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE poligon_engine poligon_build_options)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

# A test that renders: run once per graphics backend with the debug layer on, failing on
# any debug layer report. Arguments after the name are passed after the backend. Wherever it
# lives, such a test also carries the label render: a change in the renderer can break it.
function(poligon_add_render_test name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE poligon_engine poligon_build_options)
  foreach(backend d3d12 vulkan)
    add_test(NAME ${name}_${backend} COMMAND ${name} ${backend} ${ARGN})
    set_tests_properties(${name}_${backend} PROPERTIES
      LABELS render
      FAIL_REGULAR_EXPRESSION "D3D12 ERROR;D3D12 WARNING;D3D12 CORRUPTION;Validation Error;VUID-")
  endforeach()
endfunction()

# Each area's tests carry its name as a label (ctest -L render, tools/check.ps1 -Quick).
foreach(area core ecs render animation physics audio assets world ui scene editor)
  add_subdirectory(${area})
  set_property(DIRECTORY ${area} PROPERTY LABELS ${area})
endforeach()
