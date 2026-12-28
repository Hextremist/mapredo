string(RANDOM LENGTH 10 id)
set(work "${CMAKE_CURRENT_BINARY_DIR}/output-test-${id}")
set(ENV{MAPREDO_COMPRESSION} 1)
file(MAKE_DIRECTORY "${work}")
file(WRITE "${work}/input" "red blue red green\n")

function(run_mapredo expected)
  execute_process(
    COMMAND "${mapredo}" -d "${work}" -i "${work}/input" ${ARGN} "${wordcount}"
    RESULT_VARIABLE status OUTPUT_VARIABLE result ERROR_VARIABLE error)
  if(NOT status EQUAL 0 OR NOT result STREQUAL expected)
    message(FATAL_ERROR "mapredo ${ARGN} returned ${status}: ${error} (stdout: '${result}')")
  endif()
endfunction()

set(sorted "blue\t1\ngreen\t1\nred\t2\n")
run_mapredo("${sorted}" -j 1 --sort)

# Read the default output back through Mapredo's Snappy reader. Wordcount
# accepts partial counts as input, so a second reduction preserves the totals.
run_mapredo("" -j 3 --output "${work}/parts")
file(GLOB parts "${work}/parts/part-*.snappy")
list(LENGTH parts count)
if(count LESS 2)
  message(FATAL_ERROR "Expected multiple compressed partitions")
endif()
set(i 0)
foreach(part IN LISTS parts)
  file(RENAME "${part}" "${work}/parts/sort.h${i}.snappy")
  math(EXPR i "${i} + 1")
endforeach()
run_mapredo("" -j 3 --sort --reduce-only -s parts -o "${work}/counts" --no-compression)
file(READ "${work}/counts/part-0" result)
if(NOT result STREQUAL sorted)
  message(FATAL_ERROR "Unexpected round-trip result: ${result}")
endif()

run_mapredo("" -j 3 --rsort --no-compression -o "${work}/plain")
file(READ "${work}/plain/part-0" result)
if(NOT result STREQUAL "red\t2\ngreen\t1\nblue\t1\n")
  message(FATAL_ERROR "Unexpected reverse-sorted output: ${result}")
endif()

# Refuse to overwrite previous results.
execute_process(
  COMMAND "${mapredo}" -j 1 -d "${work}" -i "${work}/input"
          -o "${work}/plain" "${wordcount}"
  RESULT_VARIABLE status ERROR_QUIET)
if(status EQUAL 0)
  message(FATAL_ERROR "Reused an existing output directory")
endif()
file(REMOVE_RECURSE "${work}")
