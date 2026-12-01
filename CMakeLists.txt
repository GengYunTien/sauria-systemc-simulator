cmake_minimum_required(VERSION 3.16)
project(sauria_systemc CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(SystemCLanguage CONFIG REQUIRED)

# PE
add_library(pe_lib STATIC src/pe.cpp)
target_include_directories(pe_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(pe_lib PUBLIC SystemC::systemc)

add_executable(tb_pe tb/tb_pe.cpp)
target_link_libraries(tb_pe PRIVATE pe_lib)

# PE_ROW
add_library(pe_row_lib STATIC src/pe_row.cpp)
target_include_directories(pe_row_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(pe_row_lib PUBLIC pe_lib)

add_executable(tb_pe_row tb/tb_pe_row.cpp)
target_link_libraries(tb_pe_row PRIVATE pe_row_lib)

# SA_ARRAY
add_library(sa_array_lib STATIC src/sa_array.cpp)
target_include_directories(sa_array_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sa_array_lib PUBLIC pe_row_lib)

add_executable(tb_sa_array tb/tb_sa_array.cpp)
target_link_libraries(tb_sa_array PRIVATE sa_array_lib)

add_executable(tb_gemm tb/tb_gemm.cpp)
target_link_libraries(tb_gemm PRIVATE sa_array_lib)

# CTest integration
enable_testing()
add_test(NAME tb_pe COMMAND tb_pe)
add_test(NAME tb_pe_row COMMAND tb_pe_row)
add_test(NAME tb_sa_array COMMAND tb_sa_array)
add_test(NAME tb_gemm COMMAND tb_gemm)