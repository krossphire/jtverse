cmake_minimum_required (VERSION 3.16)
project (jtverse_alpha12_tests LANGUAGES CXX)

set (CMAKE_CXX_STANDARD 17)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable (test_alpha12
  test_alpha12.cpp
  ../Alpha4Common.cpp
  ../LogQueue.cpp
  ../MultiQsoSequencer.cpp
  ../ManualAdd.cpp
  ../MultiStreamTx.cpp
)
target_compile_definitions (test_alpha12 PRIVATE OMNIJT_RX_ONLY=1)

target_include_directories (test_alpha12 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
