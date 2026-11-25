cmake_minimum_required(VERSION 3.21...3.31)

# Top-level builds get their dependencies from vcpkg (vcpkg.json) when VCPKG_ROOT is set.
# A host application that adds CyEIP with add_subdirectory() supplies them itself.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR AND NOT DEFINED CMAKE_TOOLCHAIN_FILE
   AND DEFINED ENV{VCPKG_ROOT} AND EXISTS "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "vcpkg toolchain")
endif()

project(CyEIP VERSION 0.1.0 LANGUAGES CXX
        DESCRIPTION "Cy External Interface Protocol: run an application's capabilities locally, on a remote peer or through a service")

# A host's plain set(CYEIP_...) before add_subdirectory() wins over the cache defaults below.
cmake_policy(SET CMP0126 NEW)

# CyEIP does not use C++20 modules. Without this, CMake 3.28+ scans every C++20 source
# and needs clang-scan-deps, which Linux distributions ship in a separate package.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(CYEIP_TOP_LEVEL ON)
else()
    set(CYEIP_TOP_LEVEL OFF)
endif()

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
set(CYEIP_ALL_MODULES Core Std Net Peer Host OpenAI Cli)
set(CYEIP_MODULES "All" CACHE STRING
    "Modules to build: All, or a list among ${CYEIP_ALL_MODULES} (dependencies are added automatically)")
option(CYEIP_BUILD_RELAY "Build the cyeip-relay executable (needs Net)" ${CYEIP_TOP_LEVEL})
option(CYEIP_BUILD_EXAMPLES "Build the examples" ${CYEIP_TOP_LEVEL})
option(CYEIP_BUILD_TESTS "Build the tests" ${CYEIP_TOP_LEVEL})
option(CYEIP_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(CYEIP_BUILD_FUZZERS "Build the libFuzzer targets (Clang)" OFF)
option(CYEIP_INSTALL "Generate the install and find_package(CyEIP) rules" ${CYEIP_TOP_LEVEL})

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CyEIPHelpers)

# Dependency closure: each module lists the modules it needs.
set(CYEIP_DEPS_Core "")
set(CYEIP_DEPS_Std Core)
set(CYEIP_DEPS_Net Core)
set(CYEIP_DEPS_Peer Net)
set(CYEIP_DEPS_Host Net)
set(CYEIP_DEPS_OpenAI Std Net)
set(CYEIP_DEPS_Cli Peer Host)
cyeip_resolve_modules(CYEIP_ENABLED_MODULES "${CYEIP_MODULES}")
if(CYEIP_BUILD_RELAY AND NOT "Net" IN_LIST CYEIP_ENABLED_MODULES)
    list(APPEND CYEIP_ENABLED_MODULES Net)
    cyeip_resolve_modules(CYEIP_ENABLED_MODULES "${CYEIP_ENABLED_MODULES}")
endif()
message(STATUS "CyEIP ${PROJECT_VERSION} modules: ${CYEIP_ENABLED_MODULES}")

# ---------------------------------------------------------------------------
# Generated headers
# ---------------------------------------------------------------------------
set(CYEIP_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file(cmake/Version.h.in "${CYEIP_GENERATED_INCLUDE_DIR}/cyeip/Version.h" @ONLY)

# ---------------------------------------------------------------------------
# Modules
# ---------------------------------------------------------------------------
find_package(reflectcpp CONFIG REQUIRED)
find_package(Threads REQUIRED)

# Every target that includes Boost headers must use exactly these definitions: they change
# the layout of Asio and Beast types (any_io_executor, string_view), and mixing them in one
# program is an ODR violation that crashes at run time on Linux.
set(CYEIP_BOOST_DEFINITIONS BOOST_ASIO_NO_DEPRECATED BOOST_BEAST_USE_STD_STRING_VIEW
    $<$<PLATFORM_ID:Windows>:_WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX>)

cyeip_add_module(Core SOURCES
    src/core/Version.cpp src/core/Modules.cpp src/core/Error.cpp src/core/Sha256.cpp
    src/core/Resource.cpp src/core/Job.cpp src/core/Connection.cpp src/core/LocalProvider.cpp
    src/core/Runtime.cpp src/core/Config.cpp src/core/Msgpack.cpp)
target_include_directories(cyeip_core PUBLIC
    $<BUILD_INTERFACE:${CYEIP_GENERATED_INCLUDE_DIR}>)
target_link_libraries(cyeip_core PUBLIC reflectcpp::reflectcpp Threads::Threads)

if("Std" IN_LIST CYEIP_ENABLED_MODULES)
    cyeip_add_module(Std SOURCES src/std/Module.cpp DEPENDS Core)
endif()
if("Net" IN_LIST CYEIP_ENABLED_MODULES)
    find_package(boost_asio CONFIG REQUIRED)
    find_package(boost_beast CONFIG REQUIRED)
    find_package(OpenSSL REQUIRED)
    cyeip_add_module(Net SOURCES src/net/Frame.cpp src/net/Tls.cpp src/net/Transport.cpp src/net/Relay.cpp src/net/Secure.cpp DEPENDS Core)
    target_link_libraries(cyeip_net PRIVATE Boost::asio Boost::beast PUBLIC OpenSSL::SSL OpenSSL::Crypto)
    target_compile_definitions(cyeip_net PRIVATE ${CYEIP_BOOST_DEFINITIONS})
    if(WIN32)
        target_link_libraries(cyeip_net PUBLIC ws2_32 mswsock crypt32)
    endif()
endif()
if("Peer" IN_LIST CYEIP_ENABLED_MODULES)
    cyeip_add_module(Peer SOURCES src/peer/Peer.cpp DEPENDS Net)
endif()
if("Host" IN_LIST CYEIP_ENABLED_MODULES)
    cyeip_add_module(Host SOURCES src/host/Host.cpp DEPENDS Net)
endif()
if("OpenAI" IN_LIST CYEIP_ENABLED_MODULES)
    cyeip_add_module(OpenAI SOURCES src/adapters/openai/OpenAI.cpp DEPENDS Std Net)
    target_link_libraries(cyeip_openai PRIVATE Boost::asio Boost::beast)
    target_compile_definitions(cyeip_openai PRIVATE ${CYEIP_BOOST_DEFINITIONS})
endif()

if("Cli" IN_LIST CYEIP_ENABLED_MODULES)
    cyeip_add_module(Cli SOURCES src/cli/Cli.cpp DEPENDS Peer Host)
endif()

# Umbrella target: links every enabled module and tells code which ones are present.
add_library(cyeip INTERFACE)
add_library(CyEIP::CyEIP ALIAS cyeip)
set_target_properties(cyeip PROPERTIES EXPORT_NAME CyEIP)
foreach(module IN LISTS CYEIP_ENABLED_MODULES)
    string(TOLOWER "${module}" lower)
    string(TOUPPER "${module}" upper)
    target_link_libraries(cyeip INTERFACE cyeip_${lower})
    target_compile_definitions(cyeip INTERFACE CYEIP_HAS_${upper}=1)
endforeach()

# ---------------------------------------------------------------------------
# Executables, examples, tests
# ---------------------------------------------------------------------------
if(CYEIP_BUILD_RELAY)
    add_executable(cyeip_relay relay/main.cpp)
    set_target_properties(cyeip_relay PROPERTIES OUTPUT_NAME cyeip-relay)
    cyeip_configure_target(cyeip_relay)
    target_link_libraries(cyeip_relay PRIVATE CyEIP::Net)
endif()

if(CYEIP_BUILD_TESTS)
    enable_testing()
    # Read by the sanitizers only (linux-asan, linux-tsan presets): any undefined behaviour
    # or data race fails the test, and known third-party leaks are suppressed.
    set(CYEIP_TEST_ENVIRONMENT
        "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1"
        "TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1"
        "LSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/tools/lsan.supp")
endif()

if(CYEIP_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(CYEIP_BUILD_TESTS)
    add_subdirectory(tests)
endif()

if(CYEIP_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "CYEIP_BUILD_FUZZERS needs Clang (libFuzzer)")
    endif()
    add_subdirectory(fuzz)
endif()

if(CYEIP_INSTALL)
    include(CyEIPInstall)
endif()
