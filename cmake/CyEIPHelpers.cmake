# Shared build settings and module helpers for CyEIP.

include_guard(GLOBAL)
include(GNUInstallDirs)

# Expands "All" and adds the dependencies of every requested module (CYEIP_DEPS_<Module>).
function(cyeip_resolve_modules out_var requested)
    if(requested STREQUAL "All" OR requested STREQUAL "")
        set(requested ${CYEIP_ALL_MODULES})
    endif()
    set(result "")
    set(pending ${requested})
    while(pending)
        list(POP_FRONT pending module)
        if(NOT module IN_LIST CYEIP_ALL_MODULES)
            message(FATAL_ERROR "CYEIP_MODULES: unknown module '${module}' (known: ${CYEIP_ALL_MODULES})")
        endif()
        if(NOT module IN_LIST result)
            list(APPEND result ${module})
            list(APPEND pending ${CYEIP_DEPS_${module}})
        endif()
    endwhile()
    # Keep the canonical order so that build logs stay stable.
    set(ordered "")
    foreach(module IN LISTS CYEIP_ALL_MODULES)
        if(module IN_LIST result)
            list(APPEND ordered ${module})
        endif()
    endforeach()
    set(${out_var} ${ordered} PARENT_SCOPE)
endfunction()

# C++20, warnings and platform flags shared by every CyEIP target.
function(cyeip_configure_target target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(CYEIP_BUILD_FUZZERS)
        # Coverage for libFuzzer; the fuzz targets themselves add -fsanitize=fuzzer.
        target_compile_options(${target} PRIVATE -fsanitize=fuzzer-no-link)
    endif()
    set_target_properties(${target} PROPERTIES
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        # MSVC and clang-cl.
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus /bigobj)
        if(CYEIP_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
        if(CYEIP_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# cyeip_add_module(<Name> SOURCES <files...> [DEPENDS <modules...>])
# Creates the static library cyeip_<name> and its alias CyEIP::<Name>.
function(cyeip_add_module name)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPENDS" ${ARGN})
    string(TOLOWER "${name}" lower)
    set(target cyeip_${lower})
    add_library(${target} STATIC ${ARG_SOURCES})
    add_library(CyEIP::${name} ALIAS ${target})
    set_target_properties(${target} PROPERTIES EXPORT_NAME ${name})
    cyeip_configure_target(${target})
    target_include_directories(${target} PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    foreach(dep IN LISTS ARG_DEPENDS)
        string(TOLOWER "${dep}" dep_lower)
        target_link_libraries(${target} PUBLIC cyeip_${dep_lower})
    endforeach()
    set_property(GLOBAL APPEND PROPERTY CYEIP_MODULE_TARGETS ${target})
endfunction()
