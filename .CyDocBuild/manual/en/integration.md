---
id: integration
title: Integrate the C++ library
description: Link selected modules and build a complete local or remote application.
section: Development
order: 2
revision: 3
kind: guide
previous: quickstart
next: capabilities
---

## Add the source tree {#cmake}

For an existing model or compute engine, follow the [engine implementation guide](doc:engine-integration), including model lifetime, GPU scheduling, UI callbacks and a runnable reference application.

Place CyEIP under `external/CyEIP`. Your parent project supplies the dependency toolchain; adding the subdirectory does not initialize vcpkg for the parent.

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyApp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CYEIP_MODULES "Core;Cli" CACHE STRING "" FORCE)
add_subdirectory(external/CyEIP)
add_executable(myapp main.cpp)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

`Cli` brings in `Peer`, `Host`, `Net` and `Core`. For a local-only application, choose `Core` and link `CyEIP::Core`. Add `OpenAI` only when you need the chat service adapter. reflect-cpp is part of the public type interface; consumers need its headers through the linked CMake target. Boost and OpenSSL types do not appear in CyEIP's public headers.

## A complete application {#example}

Save this as `main.cpp` for the CMake project above. The same binary performs local addition, acts as a host, or selects a peer through the shared CLI flags.

```cpp
#include <cyeip/CyEIP.h>
#include <cstdio>

struct AddRequest { int left = 0; int right = 0; };
struct AddResult { int sum = 0; };
struct Add {
    static constexpr std::string_view name = "myapp.add";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = AddRequest;
    using Result = AddResult;
};

int main(int argc, char** argv) {
    auto options = cyeip::cli::parse(argc, argv);
    if (!options) {
        std::fprintf(stderr, "%s\n", options.error().describe().c_str());
        return 2;
    }
    if (options->help) {
        std::fputs(cyeip::cli::usage().c_str(), stdout);
        return 0;
    }
    cyeip::Runtime runtime({.appId = "example.myapp", .appVersion = "1.0.0"});
    runtime.provide<Add>([](const AddRequest& request, cyeip::Emitter<Add>&) {
        return AddResult{request.left + request.right};
    });
    cyeip::cli::Reporter reporter(runtime, stderr, options->verbose);
    auto applied = cyeip::cli::apply(runtime, *options);
    if (!applied) {
        std::fprintf(stderr, "%s\n", applied.error().describe().c_str());
        return 2;
    }
    if (options->serve)
        return cyeip::cli::serve(runtime, *options);
    auto job = runtime.start<Add>({20, 22});
    auto result = job.wait();
    if (!result) {
        std::fprintf(stderr, "%s\n", result.error().describe().c_str());
        return 1;
    }
    std::printf("%d via %s\n", result->sum, job.provider().c_str());
    return 0;
}
```

Keep the runtime alive while its jobs, providers and host are in use. Keep a `Reporter` alive while its registered listener can run. Local handlers run on workers; queued application callbacks run while you [poll or wait](doc:jobs#events).

## Use an installed package {#package}

After building and installing CyEIP, point `CMAKE_PREFIX_PATH` at the install prefix and retain your dependency toolchain:

```cmake
find_package(CyEIP CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

`CyEIP::Cli` links its dependencies transitively. The `CyEIP::CyEIP` umbrella additionally sets `CYEIP_HAS_<MODULE>` defines used by `<cyeip/CyEIP.h>` and `installAll()`. When linking only individual targets, include their specific headers and install provider factories explicitly as needed.
