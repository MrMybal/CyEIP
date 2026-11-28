<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/en/overview">Manual</a><br>
      <a href="Documentation/Documentation.html#/en/quickstart">Quickstart</a><br>
      <a href="Documentation/Documentation.html#/en/api">Public API</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <strong>Cy External Interface Protocol</strong><br>
      <sub>C++20 · Local · Peer · Service</sub>
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>Library license</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.md"><strong>0.1.0</strong></a><br><strong>IN DEVELOPMENT</strong></p>
      <p><sub>Windows · Linux<br>macOS preset; not yet verified</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">CyEIP</h1>

A C++20 library for application developers who want to run the same typed task in a local engine, on another instance of their application, or through an external service while keeping the same calling code.

> **IN DEVELOPMENT · 0.1.0**
>
> The local runtime, peer/host protocol, relay and optional chat adapter are implemented. Public contracts are still evolving. Read the [version notes and known limitations](VERSION.md).

## What CyEIP does

Your application declares capabilities as reflected C++ structs and registers its engine with `provide<C>()`. Callers use `start<C>()` and receive a typed job. Routes choose `local`, `peer:<name>` or `service:<name>`, with an explicit fallback list.

The remote host is **the same application** started with `--serve`. It runs only registered, eligible capabilities. An external service uses an adapter; the optional OpenAI-compatible adapter implements `llm.chat` from `Std`. Core contains no application-specific capability.

CyEIP has no GUI dependency. Local handlers run on workers; application callbacks run when the application polls or dispatches its event queue.

## Features

- **Typed contracts:** unary, server-streaming, client-streaming and bidirectional shapes, capability versions and placement constraints.
- **Jobs:** incremental chunks, progress, cooperative cancellation and input streams.
- **Resources:** file and memory inputs, SHA-256 addressing, host caching and downloaded output resources.
- **Network deployment:** direct connections, TLS tunnels, reverse connections and a standalone relay.
- **Transport protection:** TLS, certificate pinning, host tokens and end-to-end encryption through the relay.
- **Bounded reconnection:** session resumption and replay during the configured host grace period.
- **Optional service integration:** text chat through an OpenAI-compatible endpoint such as a separately configured local model server.

### A small local capability

Link `CyEIP::Core` for this complete example:

```cpp
#include <cyeip/Runtime.h>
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

int main() {
    cyeip::Runtime runtime({.appId = "example.myapp", .appVersion = "1.0.0"});
    runtime.provide<Add>([](const AddRequest& request, cyeip::Emitter<Add>&) {
        return AddResult{request.left + request.right};
    });
    auto result = runtime.start<Add>({20, 22}).wait();
    if (!result) {
        std::fprintf(stderr, "%s\n", result.error().describe().c_str());
        return 1;
    }
    std::printf("%d\n", result->sum);
    return 0;
}
```

The [integration guide](Documentation/Documentation.html#/en/integration/example) adds a complete client/host command line. For a UI, call `runtime.poll()` each frame instead of waiting in the frame.

---

## Installation

Build from this source checkout and link the modules your application needs. Requirements are CMake 3.25+ for the presets, Ninja, a C++20 compiler and vcpkg. Clang is the reference compiler; MSVC 2022 and GCC 12+ are supported. Windows requires the Visual Studio C++ tools; the script locates its bundled vcpkg. On Linux/macOS, set `VCPKG_ROOT`.

```powershell
.\tools\check.ps1
.\build\windows-clang\examples\Debug\cyeip-demo.exe generate "hello" 12
```

```sh
tools/check.sh
./build/linux-clang/examples/Debug/cyeip-demo generate "hello" 12
```

The scripts configure, build, test, check module isolation and consume the installed package through `find_package`. The project uses local verification rather than hosted CI. macOS has a preset but remains unverified. See [quickstart](Documentation/Documentation.html#/en/quickstart) for paths and prerequisites.

## Source, build and required libraries

The pinned [vcpkg manifest](vcpkg.json) supplies reflect-cpp (MessagePack), Boost.Asio/Beast and OpenSSL. A parent project using `add_subdirectory()` supplies its own dependency toolchain.

```cmake
set(CYEIP_MODULES "Core;Cli" CACHE STRING "" FORCE)
add_subdirectory(external/CyEIP)
add_executable(myapp main.cpp)
target_compile_features(myapp PRIVATE cxx_std_20)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

| Target | Role | CyEIP dependencies |
| --- | --- | --- |
| `CyEIP::Core` | Runtime, contracts, routing, jobs, resources, JSON configuration | None |
| `CyEIP::Std` | Optional `llm.chat` contract | Core |
| `CyEIP::Net` | Protocol, WebSockets, TLS, relay and encryption | Core |
| `CyEIP::Peer` | Remote provider for callers | Net |
| `CyEIP::Host` | Expose the application's local implementations | Net |
| `CyEIP::OpenAI` | OpenAI-compatible text chat service adapter | Std, Net |
| `CyEIP::Cli` | Shared options, connection reports and host loop | Peer, Host |
| `CyEIP::CyEIP` | Every enabled module and its feature defines | Selected modules |

`cyeip-demo` demonstrates local/peer/service work. `cyeip-relay` is a separate network relay. Module dependencies are added automatically. The installed package exposes the same library targets.

<details>
<summary>Other compilers, smaller machines and sanitizers</summary>

```powershell
.\tools\check.ps1 -Preset windows-msvc -Config Release
```

```sh
tools/check.sh -j 1
tools/check.sh -p linux-gcc
tools/check.sh -p linux-asan --skip-isolation --skip-package
tools/check.sh -p linux-tsan --skip-isolation --skip-package
```

Clang libFuzzer targets are available through `windows-clang-fuzz` and `linux-fuzz`. They are development tools, not application runtime dependencies.

</details>

## Run work on another machine

| Mode | Connection | Guide |
| --- | --- | --- |
| Direct | Client dials a TLS host | [Direct TLS](Documentation/Documentation.html#/en/network/direct) |
| Tunnel | Public TLS tunnel forwards to host loopback | [Tunnel / notebooks](Documentation/Documentation.html#/en/network/tunnel) |
| Reverse | Host dials a waiting client | [Reverse connection](Documentation/Documentation.html#/en/network/reverse) |
| Relay | Both connect to `cyeip-relay` | [Relay](Documentation/Documentation.html#/en/network/relay) |

Clients need the host token. Pin self-signed certificates to the endpoint being dialed. The host retains disconnected sessions for 60 seconds by default; resumption is bounded and does not survive a host restart. A local fallback can run a job if a peer is unavailable; inspect the job's provider when diagnosing deployment.

---

## License

CyEIP is licensed under the **[MIT License](LICENSE)**. Copyright (c) 2026 Cyberalien. Keep the copyright and permission notice when redistributing the software.

### Third-party libraries

| Library · source | License · terms | Use / scope |
| --- | --- | --- |
| [reflect-cpp 0.20.0](https://github.com/getml/reflect-cpp) | [MIT](.CyDocBuild/assets/notices/reflect-cpp.txt) | Public reflection and serialization; all modules |
| [MessagePack C 6.1.0](https://github.com/msgpack/msgpack-c) | [Boost Software License 1.0](.CyDocBuild/assets/notices/msgpack-c.txt) | reflect-cpp's serialization backend |
| [CTRE 3.10.0](https://github.com/hanickadot/compile-time-regular-expressions) | [Apache 2.0](.CyDocBuild/assets/notices/ctre.txt) | Transitive compile-time dependency |
| [Boost 1.88.0](https://www.boost.org/) | [Boost Software License 1.0](.CyDocBuild/assets/notices/boost.txt) | Asio, Beast and supporting libraries; network modules |
| [OpenSSL 3.5.2](https://www.openssl.org/) | [Apache 2.0 and notices](.CyDocBuild/assets/notices/openssl.txt) | TLS and cryptography; network modules |
| [CyDoc 0.2.0](https://github.com/MrMybal/CyDoc) | [MIT](.CyDocBuild/assets/notices/cydoc.txt) | Documentation reader and generation |
| [Marked](https://github.com/markedjs/marked), [Prism](https://prismjs.com/), [esbuild](https://github.com/evanw/esbuild) | [MIT](.CyDocBuild/assets/notices/marked.txt), [MIT](.CyDocBuild/assets/notices/prism.txt), [MIT](.CyDocBuild/assets/notices/esbuild.txt) | Documentation compilation, highlighting and bundling |

This index reflects the installed manifest resolution. Retain the complete notices for all components you distribute. Service, model, compiler and system runtime terms are separate from CyEIP's MIT license.

## References and links

The offline manual uses CyDoc 0.2.0. Start with [build and first jobs](Documentation/Documentation.html#/en/quickstart), follow [C++ integration](Documentation/Documentation.html#/en/integration), or jump to [connection diagnostics](Documentation/Documentation.html#/en/troubleshooting/diagnosis). The reader includes a topic tree, search, a module graph and a guided reading path. Copy the complete `Documentation/` folder and open `Documentation.html` directly; reading needs no Node.js or server.

- [Implementation guide for AI and compute applications](Documentation/Documentation.html#/en/engine-integration) · [Runnable engine reference](examples/engine-reference/README.md).
- [English manual](Documentation/Documentation.html#/en/overview) · [French manual](Documentation/Documentation.html#/fr/overview): open the local HTML file with its complete `DocData/` directory.
- [Version notes](VERSION.md) · [Troubleshooting](Documentation/Documentation.html#/en/troubleshooting).
- [Design document](docs/DESIGN.md) — original French design; the manual describes the current public usage.
- [Complete demo](examples/demo/main.cpp) · [Public headers](include/cyeip).

<details>
<summary><strong>AI Usage</strong></summary>

- [Project instructions](AGENTS.md) — repository rules and local verification entry points.
- [Documentation guide for agents](Documentation/DocAI.md) — generated reader structure and page routes.

</details>
