set(root "${CMAKE_CURRENT_BINARY_DIR}/input-test")
file(MAKE_DIRECTORY "${root}/work" "${root}/empty" "${root}/data/nested")
string(ASCII 239 187 191 bom)
file(WRITE "${root}/data/first" "${bom}red blue\r\nred")
file(WRITE "${root}/data/second file" "${bom}blue")
file(WRITE "${root}/data/empty" "")
file(WRITE "${root}/data/header" "${bom}")
file(WRITE "${root}/data/.hidden" "skip\n")
file(WRITE "${root}/data/nested/file" "skip\n")

function(check_input threads input plugin expected)
  execute_process(
    COMMAND "${mapredo}" -j "${threads}" -d "${root}/work" --sort
            --input "${input}" ${ARGN} "${plugin}"
    TIMEOUT 20
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(NOT status EQUAL 0 OR NOT output STREQUAL expected)
    message(FATAL_ERROR "Reading ${input} with -j ${threads} returned ${status}: ${error}\nExpected '${expected}', got '${output}'")
  endif()
endfunction()

check_input(1 "${root}/data" "${wordcount}" "blue\t2\nred\t2\n")
check_input(2 "${root}/data" "${wordcount}" "blue\t2\nred\t2\n")
check_input(1 "${root}/data/second file" "${wordcount}" "blue\t1\n")
check_input(1 "${root}/empty" "${wordcount}" "")

# With one worker, each small file can send the reader back to wait for a buffer.
file(MAKE_DIRECTORY "${root}/many")
foreach(i RANGE 1 512)
  file(WRITE "${root}/many/${i}" "${bom}red")
endforeach()
check_input(1 "${root}/many" "${wordcount}" "red\t512\n")

# Force compressed intermediate runs while sorting records from many files.
file(MAKE_DIRECTORY "${root}/numbers")
foreach(i RANGE 1 40)
  file(WRITE "${root}/numbers/${i}" "word${i}\t${i}")
  string(APPEND sorted "word${i}\t${i}\n")
endforeach()
check_input(2 "${root}/numbers" "${numvalue}" "${sorted}" -b 256 -f 6)
