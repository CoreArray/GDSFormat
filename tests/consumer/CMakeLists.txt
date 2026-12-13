# Builds the examples against an installed libCoreArray via find_package, to
# check the installed CMake package:
#   cmake -S tests/consumer -B build-consumer -DCMAKE_PREFIX_PATH=<prefix>
cmake_minimum_required(VERSION 3.16)
project(CoreArrayConsumer LANGUAGES C CXX)

find_package(CoreArray 1.2 REQUIRED)

set(examples ${CMAKE_CURRENT_SOURCE_DIR}/../../examples)
add_executable(capi_smoke ${examples}/capi_smoke.c)
target_link_libraries(capi_smoke PRIVATE CoreArray::CoreArray)
add_executable(smoke_test ${examples}/smoke_test.cpp)
target_link_libraries(smoke_test PRIVATE CoreArray::CoreArray)
add_executable(snp_example ${examples}/snp_example.c)
target_link_libraries(snp_example PRIVATE CoreArray::CoreArray)
add_executable(snp_example_cpp ${examples}/snp_example.cpp)
target_link_libraries(snp_example_cpp PRIVATE CoreArray::CoreArray)
add_executable(seq_example ${examples}/seq_example.c)
target_link_libraries(seq_example PRIVATE CoreArray::CoreArray)
add_executable(seq_example_cpp ${examples}/seq_example.cpp)
target_link_libraries(seq_example_cpp PRIVATE CoreArray::CoreArray)
