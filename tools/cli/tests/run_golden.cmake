# Runs bsn-decode on <DIR>/<NAME>.hex and compares stdout with <NAME>.out, stderr with <NAME>.err
# (when it exists) and the exit code with <NAME>.exit (default 0).
# Inputs: -DEXE -DNAME -DDIR -DMODE=stdin|arg
set(input "${DIR}/${NAME}.hex")
if(EXISTS "${DIR}/${NAME}.exit")
  file(READ "${DIR}/${NAME}.exit" expect_exit)
  string(STRIP "${expect_exit}" expect_exit)
else()
  set(expect_exit 0)
endif()

if(MODE STREQUAL "stdin")
  execute_process(COMMAND "${EXE}" INPUT_FILE "${input}"
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
else()
  execute_process(COMMAND "${EXE}" "${input}"
    OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
endif()

if(NOT rc EQUAL expect_exit)
  message(FATAL_ERROR "${NAME} (${MODE}): exit code ${rc}, expected ${expect_exit}\nstderr: ${err}")
endif()

file(READ "${DIR}/${NAME}.out" expected)
if(NOT out STREQUAL expected)
  message(FATAL_ERROR "${NAME} (${MODE}): stdout differs\n--- expected ---\n${expected}\n--- got ---\n${out}")
endif()

if(EXISTS "${DIR}/${NAME}.err")
  file(READ "${DIR}/${NAME}.err" expected_err)
  if(NOT err STREQUAL expected_err)
    message(FATAL_ERROR "${NAME} (${MODE}): stderr differs\n--- expected ---\n${expected_err}\n--- got ---\n${err}")
  endif()
elseif(NOT expect_exit EQUAL 0 AND err STREQUAL "")
  message(FATAL_ERROR "${NAME} (${MODE}): expected an error message on stderr")
endif()
