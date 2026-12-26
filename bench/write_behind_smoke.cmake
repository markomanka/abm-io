# SPDX-License-Identifier: Apache-2.0
# Runs bench/write_behind small in an empty directory: once to the end, then
# killed after its last request and resumed from what it left.
file(REMOVE_RECURSE ${DIR})
execute_process(COMMAND ${BENCH} --dir ${DIR}/whole --mode ${MODE} --workers 2 --quick
                RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "the run to the end failed: ${r}")
endif()
execute_process(COMMAND ${BENCH} --dir ${DIR}/killed --mode ${MODE} --workers 2 --quick
                        --die-after-last-request RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "the run to be killed failed before that: ${r}")
endif()
execute_process(COMMAND ${BENCH} --dir ${DIR}/killed --workers 2 --quick --resume-only
                RESULT_VARIABLE r OUTPUT_VARIABLE out)
message(STATUS "${out}")
if(NOT r EQUAL 0 OR NOT out MATCHES "\"restored_step\": [0-9]+")
  message(FATAL_ERROR "no exact checkpoint after a killed run: ${r}")
endif()
file(REMOVE_RECURSE ${DIR})
