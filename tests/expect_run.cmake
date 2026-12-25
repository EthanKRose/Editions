# cmake -DPROGRAM=<exe> [-DARGUMENT=<text>] -DEXPECT=<text> -DEXIT=zero|nonzero -P expect_run.cmake
# Requires both the message and the exit status; CTest's PASS_REGULAR_EXPRESSION would ignore the status.
execute_process(COMMAND "${PROGRAM}" ${ARGUMENT} TIMEOUT 30
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
string(FIND "${out}${err}" "${EXPECT}" at)
if(at EQUAL -1)
    message(FATAL_ERROR "expected message not found: ${EXPECT} (exit: ${code})")
endif()
if((EXIT STREQUAL "zero" AND NOT code STREQUAL "0") OR (EXIT STREQUAL "nonzero" AND code STREQUAL "0"))
    message(FATAL_ERROR "wrong exit status: ${code}")
endif()
