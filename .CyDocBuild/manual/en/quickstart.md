---
id: quickstart
title: Build and try CyEIP
description: Build the library and run streaming and file-transfer demonstrations.
section: Start
order: 1
revision: 2
parent: overview
kind: guide
previous: overview
next: integration
---

## Requirements {#requirements}

**Goal:** build CyEIP, stream a first local job and obtain a file result. Run the commands from the checkout root. Choose the Windows or Unix build section, then continue at **Run the demonstration**.

Use CMake 3.25 or later for the supplied presets, Ninja, a C++20 compiler and vcpkg. Clang is the reference compiler; the project also supports MSVC 2022 and GCC 12+. Windows needs the Visual Studio C++ tools. The Windows script finds Visual Studio's bundled vcpkg automatically. On other systems, set `VCPKG_ROOT` to your vcpkg installation.

The manifest pins its baseline and requests reflect-cpp with MessagePack support, Boost.Asio, Boost.Beast and OpenSSL. Dependency builds can take substantially longer than CyEIP itself.

## Build on Windows {#windows}

From the checkout root in PowerShell:

```powershell
.\tools\check.ps1
# To use MSVC instead of clang-cl:
.\tools\check.ps1 -Preset windows-msvc -Config Release
```

The script loads the Visual Studio environment, configures, builds, runs tests, checks isolated modules and installs a package consumed through `find_package`.

## Build on Linux or macOS {#unix}

With the compiler, CMake, Ninja and vcpkg available in your shell:

```sh
tools/check.sh
# Use less memory on a small machine:
tools/check.sh -j 1
```

The script selects the platform's Clang preset. macOS still needs target validation. To use a preset directly, enter the appropriate compiler environment and set `VCPKG_ROOT` first:

```sh
cmake --preset linux-clang
cmake --build --preset linux-clang-release
```

## Run the demonstration {#demo}

```steps
{"items":[{"title":"Stream a local job","body":"Run the `generate` command below with 12 words.","result":"Words arrive progressively. The final summary names provider `local`.","troubleshooting":"If the executable is absent, complete the build for the selected configuration. See [build remedies](doc:troubleshooting#build)."},{"title":"Send a file and read its report","body":"Create the three-word input, then run `wordcount` as shown below.","result":"The output reports three words and prints the generated report resource.","troubleshooting":"Use an input file that exists relative to the terminal working directory."},{"title":"Move the same job to a host","body":"Follow the [two-terminal loopback tutorial](doc:network#loopback).","result":"The same generation reports provider `peer:remote`.","troubleshooting":"A successful job can have fallen back to local. Check the actual provider and the [diagnostic table](doc:troubleshooting#diagnosis)."}]}
```

Windows Debug executables are in `build/windows-clang/examples/Debug/`; Linux Release executables are in `build/linux-clang/examples/Release/`. The relay is in the corresponding build directory's `Debug/` or `Release/` folder.

```powershell
.\build\windows-clang\examples\Debug\cyeip-demo.exe generate "hello" 12
.\build\windows-clang\examples\Debug\cyeip-demo.exe status
'one two three' | Set-Content .\build\sample.txt
.\build\windows-clang\examples\Debug\cyeip-demo.exe wordcount .\build\sample.txt
```

```sh
./build/linux-clang/examples/Release/cyeip-demo generate "hello" 12
printf 'one two three\n' > build/sample.txt
./build/linux-clang/examples/Release/cyeip-demo wordcount build/sample.txt
```

`generate` is a deterministic demonstration, not an installed language model. It streams words and reports its provider. `wordcount` takes a file and produces a report resource. `where` is deliberately local-only. `status` shows provider selection. For a real chat service, see [services](doc:services).

## Continue {#next}

Try [a host on loopback](doc:network#loopback), then [integrate CyEIP](doc:integration). In the commands throughout this manual, `cyeip-demo` means the executable built above, made available on your PATH or invoked with its full path.
