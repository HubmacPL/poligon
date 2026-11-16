# Sound mixed into memory: sides, distance, delay by distance, loops, loading and cooking.
add_executable(audio_test audio_test.cpp)
target_link_libraries(audio_test PRIVATE poligon_engine poligon_build_options)
add_test(NAME audio_test COMMAND audio_test ${CMAKE_BINARY_DIR}/test_output)
