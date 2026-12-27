
add_executable(unittests
  buffer_trader.cpp
  data_reader.cpp
  plugin.cpp
  test.cpp
  ../mapredo/directory.cpp
  ../mapredo/buffer_trader.cpp
  ../mapredo/errno_message.cpp)

target_link_libraries(unittests
  ${GTEST_BOTH_LIBRARIES}
  snappy
  pthread
  ${CMAKE_DL_LIBS})
include_directories(../mapredo)

add_test (all_tests unittests)

# Use several partitions so an unsorted merge cannot pass by sorting each run.
file (WRITE "${CMAKE_CURRENT_BINARY_DIR}/numvalue.txt"
  "four\t4\none\t1\nthree\t3\nzero\t0\ntwo\t2\nminus\t-1\n")
add_test (NAME numvalue_default_sort
  COMMAND mapredo --work-dir . --threads 3 --input numvalue.txt $<TARGET_FILE:numvalue>)
set_tests_properties (numvalue_default_sort PROPERTIES PASS_REGULAR_EXPRESSION
  "minus\t-1\nzero\t0\none\t1\ntwo\t2\nthree\t3\nfour\t4")

# Force several runs so the intermediate merge must also respect --rsort.
add_test (NAME numvalue_reverse_sort
  COMMAND mapredo --work-dir . --threads 2 --buffer-size 128 --rsort
          --input numvalue.txt $<TARGET_FILE:numvalue>)
set_tests_properties (numvalue_reverse_sort PROPERTIES PASS_REGULAR_EXPRESSION
  "four\t4\nthree\t3\ntwo\t2\none\t1\nzero\t0\nminus\t-1")
