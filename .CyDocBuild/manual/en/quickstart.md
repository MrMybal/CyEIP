---
id: quickstart
title: Build and try CyEIP
description: Build the library and run streaming and file-transfer demonstrations.
section: Start
parent: overview
order: 1
revision: 1
---

## Requirements {#requirements}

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
