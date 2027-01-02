
add_test (NAME input_directory COMMAND ${CMAKE_COMMAND}
  -Dmapredo=$<TARGET_FILE:mapredo>
  -Dwordcount=$<TARGET_FILE:wordcount>
  -Dnumvalue=$<TARGET_FILE:numvalue>
  -P ${CMAKE_CURRENT_SOURCE_DIR}/input.cmake)

add_executable(unittests
  buffer_trader.cpp
  data_reader.cpp
  file_merger.cpp
  plugin.cpp
  sort_and_group.cpp
  test.cpp
  ../mapredo/directory.cpp
  ../mapredo/file_merger.cpp
  ../mapredo/settings.cpp
  ../mapredo/buffer_trader.cpp
  ../mapredo/settings.cpp
  ../mapredo/sorter.cpp
  ../mapredo/sorter_buffer.cpp
  ../mapredo/errno_message.cpp)

target_link_libraries(unittests
  ${GTEST_BOTH_LIBRARIES}
  snappy
  pthread
  ${CMAKE_DL_LIBS})
include_directories(../mapredo)

add_test (all_tests unittests)
