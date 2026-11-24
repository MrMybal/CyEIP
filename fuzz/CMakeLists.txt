# libFuzzer targets (Clang only). Enabled with -DCYEIP_BUILD_FUZZERS=ON, which also
# instruments the CyEIP libraries for coverage (see cmake/CyEIPHelpers.cmake).

if(MSVC)
    # clang-cl: lld-link does not understand -fsanitize=fuzzer, link the runtime itself.
    get_filename_component(cyeip_llvm_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB cyeip_fuzz_runtime "${cyeip_llvm_bin}/../lib/clang/*/lib/windows/clang_rt.fuzzer-x86_64.lib")
    if(NOT cyeip_fuzz_runtime)
        message(FATAL_ERROR "clang_rt.fuzzer-x86_64.lib not found next to ${CMAKE_CXX_COMPILER}")
    endif()
    list(GET cyeip_fuzz_runtime 0 cyeip_fuzz_runtime)
endif()

function(cyeip_add_fuzzer name source)
    add_executable(cyeip_fuzz_${name} ${source})
    set_target_properties(cyeip_fuzz_${name} PROPERTIES OUTPUT_NAME cyeip-fuzz-${name})
    cyeip_configure_target(cyeip_fuzz_${name})
    target_link_libraries(cyeip_fuzz_${name} PRIVATE ${ARGN})
    if(MSVC)
        target_link_libraries(cyeip_fuzz_${name} PRIVATE "${cyeip_fuzz_runtime}")
    else()
        target_compile_options(cyeip_fuzz_${name} PRIVATE -fsanitize=fuzzer)
        target_link_options(cyeip_fuzz_${name} PRIVATE -fsanitize=fuzzer)
    endif()
endfunction()

cyeip_add_fuzzer(frame FrameFuzzer.cpp CyEIP::Net)
cyeip_add_fuzzer(codec CodecFuzzer.cpp CyEIP::Core)
