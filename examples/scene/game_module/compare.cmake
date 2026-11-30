# The game's program and its module in poligon_game_host give the same state hash.
execute_process(COMMAND ${PROGRAM} --headless --ticks 120 OUTPUT_VARIABLE program RESULT_VARIABLE program_result)
execute_process(COMMAND ${HOST} ${MODULE} --headless --ticks 120 OUTPUT_VARIABLE module RESULT_VARIABLE module_result ERROR_VARIABLE module_error)
string(REGEX MATCH "state_hash=[0-9a-f]+" hash "${program}")
if(NOT program_result EQUAL 0 OR NOT module_result EQUAL 0 OR hash STREQUAL "" OR NOT module MATCHES "${hash}")
  message(FATAL_ERROR "${program}\n${module}\n${module_error}")
endif()
message(STATUS "${hash} both ways")
