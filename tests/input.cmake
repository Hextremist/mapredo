set(root "${CMAKE_CURRENT_BINARY_DIR}/input-test")
file(MAKE_DIRECTORY "${root}/work" "${root}/empty" "${root}/data/nested")
string(ASCII 239 187 191 bom)
file(WRITE "${root}/data/first" "${bom}red blue\r\nred")
file(WRITE "${root}/data/second file" "${bom}blue")
file(WRITE "${root}/data/empty" "")
file(WRITE "${root}/data/header" "${bom}")
file(WRITE "${root}/data/.hidden" "skip\n")
file(WRITE "${root}/data/nested/file" "skip\n")

function(check_input input expected)
  execute_process(
    COMMAND "${mapredo}" -j 1 -d "${root}/work" --sort --input "${input}" "${wordcount}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(NOT status EQUAL 0 OR NOT output STREQUAL expected)
    message(FATAL_ERROR "Reading ${input} returned ${status}: ${error}\nExpected '${expected}', got '${output}'")
  endif()
endfunction()

check_input("${root}/data" "blue\t2\nred\t2\n")
check_input("${root}/data/second file" "blue\t1\n")
check_input("${root}/empty" "")
