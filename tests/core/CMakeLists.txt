poligon_add_test(engine_version_test)
poligon_add_test(command_line_test)
poligon_add_test(fixed_step_clock_test)
poligon_add_test(game_loop_test)
poligon_add_test(math_test)

add_executable(image_test image_test.cpp)
target_include_directories(image_test SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
target_link_libraries(image_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME image_test COMMAND image_test ${CMAKE_BINARY_DIR}/test_output)

add_executable(input_test input_test.cpp)
target_link_libraries(input_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME input_test COMMAND input_test ${CMAKE_BINARY_DIR}/test_output)

find_package(SDL3 CONFIG REQUIRED)
add_executable(gamepad_test gamepad_test.cpp)
target_link_libraries(gamepad_test PRIVATE poligon_engine poligon_build_options SDL3::SDL3)
add_test(NAME gamepad_test COMMAND gamepad_test ${CMAKE_BINARY_DIR}/test_output)

# Crash reports: each test crashes on purpose and passes only when the report names what
# happened and the function it happened in. The timeout catches a dialog box waiting for a click.
add_executable(crash_test crash_test.cpp)
target_link_libraries(crash_test PRIVATE poligon_engine poligon_build_options)
function(poligon_add_crash_test mode expected)
  add_test(NAME crash_report_${mode}
    COMMAND crash_test ${mode} ${CMAKE_BINARY_DIR}/test_output/crash_${mode}.txt)
  set_tests_properties(crash_report_${mode} PROPERTIES PASS_REGULAR_EXPRESSION "${expected}" TIMEOUT 30)
endfunction()

poligon_add_crash_test(abort "CRASH: abort\\(\\) was called.*CrashWithAbort")
poligon_add_crash_test(fatal_error "FATAL: deliberate fatal error.*CrashWithFatalError")
poligon_add_crash_test(exception "CRASH: uncaught C\\+\\+ exception: deliberate exception")
poligon_add_crash_test(pure_call "CRASH: pure virtual function call.*CrashWithPureCall")
if(POLIGON_ASAN)
  # The sanitizer reports memory and CPU faults itself, in its own format.
  poligon_add_crash_test(null_write "AddressSanitizer: access-violation.*CrashWithNullWrite")
else()
  poligon_add_crash_test(null_write "CRASH: access violation writing address 0x0000000000000000.*CrashWithNullWrite")
  poligon_add_crash_test(division "CRASH: integer division by zero.*CrashWithDivision")
  poligon_add_crash_test(stack_overflow "CRASH: stack overflow.*CrashWithStackOverflow")
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  # Only the debug C++ library checks vector indices.
  poligon_add_crash_test(vector_index
    "CRASH: debug runtime check failed.*vector subscript out of range.*CrashWithVectorIndex")
endif()

poligon_add_test(fatal_error_test)
set_tests_properties(fatal_error_test PROPERTIES
  PASS_REGULAR_EXPRESSION "FATAL: GameLoop: ticks_per_second must be at least 1")

# Canary: proves the sanitizer build really detects memory errors.
# It passes only when AddressSanitizer prints its heap-buffer-overflow report.
if(POLIGON_ASAN)
  add_executable(asan_canary asan_canary.cpp)
  target_link_libraries(asan_canary PRIVATE poligon_build_options)
  add_test(NAME asan_canary_detects_overflow COMMAND asan_canary)
  set_tests_properties(asan_canary_detects_overflow PROPERTIES
    PASS_REGULAR_EXPRESSION "AddressSanitizer: heap-buffer-overflow")
endif()


# A test program that hits abort() or a flecs assertion reports and ends at once (test_support.h installs the
# crash handler) instead of waiting in a dialog box until CTest's timeout.
add_executable(test_abort_test test_abort_test.cpp)
target_link_libraries(test_abort_test PRIVATE poligon_engine poligon_build_options)
foreach(mode abort flecs)
  add_test(NAME test_${mode}_ends_at_once COMMAND test_abort_test ${mode})
  set_tests_properties(test_${mode}_ends_at_once PROPERTIES PASS_REGULAR_EXPRESSION "CRASH: .*Stack:;AddressSanitizer: access-violation" TIMEOUT 30)
endforeach()
