# Runs bsn-faultdemo with ARGS (a ;-list) and compares stdout with <DIR>/<NAME>.out; exit code 0.
# Inputs: -DEXE -DNAME -DDIR [-DARGS]
execute_process(COMMAND "${EXE}" ${ARGS}
  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "${NAME}: exit code ${rc}\nstderr: ${err}\nstdout: ${out}")
endif()
file(READ "${DIR}/${NAME}.out" expected)
if(NOT out STREQUAL expected)
  message(FATAL_ERROR "${NAME}: stdout differs\n--- expected ---\n${expected}\n--- got ---\n${out}")
endif()
