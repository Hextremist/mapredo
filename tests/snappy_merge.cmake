# Four runs with a limit of three force a compressed intermediate merge.
# Identical rows keep the expected output independent of directory order.
string(RANDOM LENGTH 12 id)
set(runs "snappy-${id}")
file(MAKE_DIRECTORY "${runs}")
foreach(i RANGE 1 4)
  file(WRITE "${runs}/sort.h0.n${i}" "1\titem\n")
  string(APPEND expected "item\t1\n")
endforeach()

set(ENV{MAPREDO_COMPRESSION} 1)
execute_process(
  COMMAND "${mapredo}" -d . -s "${runs}" --reduce-only -j 1 -f 3 "${numvalue}"
  RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT actual STREQUAL expected)
  message(FATAL_ERROR "Expected only reduced rows, got '${actual}' (exit ${status}) ${error}")
endif()
