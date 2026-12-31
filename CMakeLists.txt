cmake_minimum_required(VERSION 3.16)
project(sauria_systemc CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(SystemCLanguage CONFIG REQUIRED)

# PE
add_library(pe_lib STATIC src/pe.cpp)
target_include_directories(pe_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(pe_lib PUBLIC SystemC::systemc)

# SA_ARRAY (8 x 16 mesh of PEs)
add_library(sa_array_lib STATIC src/sa_array.cpp)
target_link_libraries(sa_array_lib PUBLIC pe_lib)

# Trace replay testbench: drives the model with RTL inputs, compares registers
add_executable(tb_replay tb/tb_replay.cpp)
target_link_libraries(tb_replay PRIVATE sa_array_lib)

# CTest integration
# The trace is produced from the Verilator run ("make trace"), it is not in git.
# When it is missing the test is reported as SKIPPED, not as a failure.
set(TRACE_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/traces/trace_8000"
    CACHE STRING "Trace prefix (<prefix>.bin / <prefix>.names) used by replay_stage1")
enable_testing()
add_test(NAME replay_stage1 COMMAND tb_replay ${TRACE_PREFIX})
set_tests_properties(replay_stage1 PROPERTIES SKIP_RETURN_CODE 77)