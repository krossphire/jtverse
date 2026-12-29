cmake_minimum_required (VERSION 3.16)
project (jtverse_alpha10_tests LANGUAGES CXX)

set (CMAKE_CXX_STANDARD 17)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable (test_alpha10_fixes
  test_alpha10_fixes.cpp
  ../Alpha4Common.cpp
  ../LogQueue.cpp
  ../MultiQsoSequencer.cpp
  ../ManualAdd.cpp
  ../MultiStreamTx.cpp
)

target_include_directories (test_alpha10_fixes PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_definitions (test_alpha10_fixes PRIVATE OMNIJT_RX_ONLY=1)
