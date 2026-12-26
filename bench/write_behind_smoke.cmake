# SPDX-License-Identifier: Apache-2.0
# Runs bench/write_behind small in an empty directory: once to the end, then
# killed after its last request and resumed from what it left.
file(REMOVE_RECURSE ${DIR})
file(MAKE_DIRECTORY ${DIR}/whole ${DIR}/killed)
execute_process(COMMAND ${BENCH} --mode ${MODE} --workers 2 --quick
                WORKING_DIRECTORY ${DIR}/whole RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "the run to the end failed: ${r}")
endif()
execute_process(COMMAND ${BENCH} --mode ${MODE} --workers 2 --quick
                        --die-after-last-request WORKING_DIRECTORY ${DIR}/killed RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "the run to be killed failed before that: ${r}")
endif()
execute_process(COMMAND ${BENCH} --workers 2 --quick --resume-only
                WORKING_DIRECTORY ${DIR}/killed RESULT_VARIABLE r OUTPUT_VARIABLE out)
message(STATUS "${out}")
if(NOT r EQUAL 0 OR NOT out MATCHES "\"restored_step\": [0-9]+")
  message(FATAL_ERROR "no exact checkpoint after a killed run: ${r}")
endif()
file(REMOVE_RECURSE ${DIR})
