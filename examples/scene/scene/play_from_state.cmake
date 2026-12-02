# Play from here: the game's state dumped after 60 ticks, then a run that starts from that dump at tick 60.
# Arguments: PROGRAM, LEVEL, OUT (a folder).
execute_process(COMMAND ${PROGRAM} --headless --ticks 60 --level ${LEVEL} --dump-state ${OUT}/play_from_state_60.json
                OUTPUT_VARIABLE first ERROR_VARIABLE first_error RESULT_VARIABLE first_result)
execute_process(COMMAND ${PROGRAM} --headless --ticks 60 --level ${LEVEL} --load-state ${OUT}/play_from_state_60.json --first-tick 60
                        --dump-state ${OUT}/play_from_state_120.json
                OUTPUT_VARIABLE second ERROR_VARIABLE second_error RESULT_VARIABLE second_result)
execute_process(COMMAND ${PROGRAM} --headless --ticks 1 --level ${LEVEL} --load-state ${OUT}/no_such_dump.json
                OUTPUT_VARIABLE third ERROR_VARIABLE third_error RESULT_VARIABLE third_result)
if(NOT first_result EQUAL 0 OR NOT second_result EQUAL 0 OR NOT second MATCHES "ticks=60" OR NOT third_result EQUAL 2 OR NOT third_error MATCHES "no_such_dump")
  message(FATAL_ERROR "${first}\n${first_error}\n${second}\n${second_error}\n${third}\n${third_error}")
endif()
file(READ ${OUT}/play_from_state_120.json resumed)
# The crate the game drops at tick 30 is in the dump, and is not dropped again: the run began at tick 60.
if(NOT resumed MATCHES "\"name\": \"dropped\"" OR resumed MATCHES "dropped_2")
  message(FATAL_ERROR "the resumed run did not go on from the dump")
endif()
message(STATUS "went on from the dump of tick 60")
