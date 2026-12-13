# Tests, built with -DCOREARRAY_BUILD_TESTS=ON and run with ctest. The programs
# in examples/ double as tests. Tests labelled "network" read a public GDS file
# from S3; skip them with `ctest -LE network`.

set(COREARRAY_EXAMPLES ${PROJECT_SOURCE_DIR}/examples)
set(COREARRAY_TEST_URL_S3 "s3://gds-stat/download/hapmap/hapmap_r23a.gds")
set(COREARRAY_TEST_URL_HTTPS "https://gds-stat.s3.amazonaws.com/download/hapmap/hapmap_r23a.gds")

function(corearray_test_program name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE CoreArray::CoreArray)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        # The C programs check that corearray.h is clean, strict C.
        target_compile_options(${name} PRIVATE
            $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -pedantic>)
    endif()
    set_target_properties(${name} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
endfunction()

# Each test runs in its own directory, since several write a GDS file named
# after the program into the current directory.
function(corearray_add_test name)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/run/${name})
    file(MAKE_DIRECTORY ${dir})
    add_test(NAME ${name} COMMAND ${ARGN} WORKING_DIRECTORY ${dir})
endfunction()

corearray_test_program(capi_smoke ${COREARRAY_EXAMPLES}/capi_smoke.c)
corearray_test_program(capi_ext   ${COREARRAY_EXAMPLES}/capi_ext.c)
corearray_test_program(capi_ext2  ${COREARRAY_EXAMPLES}/capi_ext2.c)
corearray_test_program(smoke_test ${COREARRAY_EXAMPLES}/smoke_test.cpp)
corearray_test_program(read_sample_files read_sample_files.c)
corearray_test_program(compression compression.c)
corearray_test_program(build_config build_config.c)

if(COREARRAY_WITH_CLOUD)
    set(with_cloud 1)
else()
    set(with_cloud 0)
endif()

corearray_add_test(build_config $<TARGET_FILE:build_config> ${PROJECT_VERSION} ${with_cloud})
corearray_add_test(capi_smoke $<TARGET_FILE:capi_smoke>)
corearray_add_test(capi_ext $<TARGET_FILE:capi_ext>)
corearray_add_test(capi_ext2 $<TARGET_FILE:capi_ext2>)
corearray_add_test(smoke_test $<TARGET_FILE:smoke_test>)
corearray_add_test(compression $<TARGET_FILE:compression>)
corearray_add_test(read_sample_files $<TARGET_FILE:read_sample_files>
    ${COREARRAY_EXAMPLES}/data/CEU_Exon.gds ${COREARRAY_EXAMPLES}/data/hapmap_geno.gds)

if(COREARRAY_WITH_CLOUD)
    corearray_test_program(cloud_smoke ${COREARRAY_EXAMPLES}/cloud_smoke.c)
    corearray_add_test(cloud_smoke $<TARGET_FILE:cloud_smoke>)

    corearray_add_test(cloud_s3 $<TARGET_FILE:cloud_smoke> ${COREARRAY_TEST_URL_S3})
    corearray_add_test(cloud_https $<TARGET_FILE:capi_ext> ${COREARRAY_TEST_URL_HTTPS})
    corearray_add_test(cloud_selection $<TARGET_FILE:capi_ext2> ${COREARRAY_TEST_URL_S3})
    set_tests_properties(cloud_s3 cloud_https cloud_selection PROPERTIES
        LABELS network TIMEOUT 300)
endif()

# The readers of genetics files (genetics/), against reference values of the
# SNPRelate and SeqArray R packages in tests/genetics/data/ (see
# make_golden.R and make_seq_golden.R there).
if(COREARRAY_WITH_GENETICS)
    set(genetics_data ${CMAKE_CURRENT_SOURCE_DIR}/genetics/data)
    corearray_test_program(snp_test genetics/snp_test.c)
    if(NOT WIN32)
        target_link_libraries(snp_test PRIVATE m)
    endif()
    corearray_test_program(seq_test genetics/seq_test.c)
    if(NOT WIN32)
        target_link_libraries(seq_test PRIVATE m)
    endif()
    corearray_test_program(snp_test_cpp genetics/snp_test_cpp.cpp)
    corearray_test_program(seq_test_cpp genetics/seq_test_cpp.cpp)
    corearray_test_program(snp_example ${COREARRAY_EXAMPLES}/snp_example.c)
    corearray_test_program(snp_example_cpp ${COREARRAY_EXAMPLES}/snp_example.cpp)
    corearray_test_program(seq_example ${COREARRAY_EXAMPLES}/seq_example.c)
    corearray_test_program(seq_example_cpp ${COREARRAY_EXAMPLES}/seq_example.cpp)
    corearray_add_test(snp_test $<TARGET_FILE:snp_test>
        ${COREARRAY_EXAMPLES}/data ${genetics_data})
    corearray_add_test(seq_test $<TARGET_FILE:seq_test>
        ${COREARRAY_EXAMPLES}/data ${genetics_data})
    corearray_add_test(snp_test_cpp $<TARGET_FILE:snp_test_cpp>
        ${COREARRAY_EXAMPLES}/data)
    corearray_add_test(snp_example $<TARGET_FILE:snp_example>
        ${COREARRAY_EXAMPLES}/data/hapmap_geno.gds)
    corearray_add_test(snp_example_cpp $<TARGET_FILE:snp_example_cpp>
        ${COREARRAY_EXAMPLES}/data/hapmap_geno.gds)
    corearray_add_test(seq_test_cpp $<TARGET_FILE:seq_test_cpp>
        ${COREARRAY_EXAMPLES}/data ${genetics_data})
    corearray_add_test(seq_example $<TARGET_FILE:seq_example>
        ${COREARRAY_EXAMPLES}/data/CEU_Exon.gds)
    corearray_add_test(seq_example_cpp $<TARGET_FILE:seq_example_cpp>
        ${COREARRAY_EXAMPLES}/data/CEU_Exon.gds)
    if(COREARRAY_WITH_CLOUD)
        # The S3 test file is a SeqArray file.
        corearray_add_test(cloud_seq $<TARGET_FILE:seq_example>
            ${COREARRAY_TEST_URL_S3})
        set_tests_properties(cloud_seq PROPERTIES LABELS network TIMEOUT 300)
    endif()
endif()
