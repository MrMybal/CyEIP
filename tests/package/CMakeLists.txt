# Consumer project used by tools/check: builds against an installed CyEIP through find_package.
cmake_minimum_required(VERSION 3.21...3.31)
project(CyEIPPackageCheck LANGUAGES CXX)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF) # no C++20 modules here (avoids needing clang-scan-deps)

find_package(CyEIP 0.1 REQUIRED CONFIG)
message(STATUS "Found CyEIP ${CyEIP_VERSION} with modules: ${CyEIP_MODULES}")

add_executable(package_check ../../examples/hello/main.cpp)
target_link_libraries(package_check PRIVATE CyEIP::CyEIP)
