# CyEIP — Cy External Interface Protocol

<sub>[English](README.md) · [Français](README.fr.md)</sub>

> **IN DEVELOPMENT · 0.1.0** — milestones M0 to M6 are implemented and tested on
> Windows and Linux. macOS is not verified yet (see [Status](#status)).

CyEIP is a C++20 library (MIT) that lets an application choose **who runs each of
its heavy tasks** without changing the calling code:

- its own engine, in-process (**local**, the default);
- **the same application** started on another machine — a LAN PC, a VPS, Google
  Colab — through the CyEIP protocol (**peer**);
- **an external service** such as an OpenAI-compatible API (**service**).

The core knows no capability: each application declares its own capabilities,
logic and, if needed, providers. CyEIP supplies the mechanism — routing with
fallback, jobs with streaming and cancellation, file transfer, the network
protocol, TLS, tokens, a relay. It has no user interface and no dependency on
Dear ImGui or CyUI. The design is in [docs/DESIGN.md](docs/DESIGN.md) (French).

## In five steps

```cpp
#include <cyeip/CyEIP.h>

// 1. Declare a capability: plain structs, serialized by field name.
struct UpscaleRequest { cyeip::Resource image; int factor = 2; };
struct UpscaleResult  { cyeip::Resource image; };
struct Upscale {
    static constexpr std::string_view name = "monapp.upscale";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = UpscaleRequest;
    using Result = UpscaleResult;
};

int main(int argc, char **argv) {
    auto cli = cyeip::cli::parse(argc, argv);             // --serve, --remote, --relay ... (see below)
    cyeip::Runtime rt({.appId = "cy.monapp", .appVersion = "1.0.0"});

    // 2. Register the local implementation (runs on a worker thread).
    rt.provide<Upscale>([&](const UpscaleRequest &req, cyeip::Emitter<Upscale> &out) -> cyeip::Result<UpscaleResult> {
        out.progress(0.5f, "upscaling");
        auto path = out.outputPath("upscaled.png");
        engine.upscale(req.image.localPath(), path, req.factor);
        return UpscaleResult{*cyeip::Resource::fromFile(path, "image/png")};
    });

    cyeip::cli::Reporter reporter(rt);                    // prints connection events
    cyeip::cli::apply(rt, *cli);                          // remote peer first, local engine as fallback
    if (cli->serve)
        return cyeip::cli::serve(rt, *cli);               // 3. same app, host mode

    // 4. Call it: local or remote, same code. The input file is uploaded, the result downloaded.
    auto job = rt.start<Upscale>({*cyeip::Resource::fromFile("in.png"), 4});
    // 5. In a CyUI / ImGui frame: rt.poll(); then read job.state(), job.progress(), job.result().
    auto result = job.wait();
}
```

## Reaching a remote host

| Mode | Host (the heavy machine) | Application (your PC) |
|---|---|---|
| Direct (LAN, VPS, open port) | `monapp --serve --listen 0.0.0.0:7777` | `monapp --remote wss://host:7777 --fingerprint sha256:… --token …` |
| Tunnel (Colab, no server) | `monapp --serve --listen 127.0.0.1:7777 --no-tls` + `cloudflared tunnel --url http://127.0.0.1:7777` | `monapp --remote https://xxxx.trycloudflare.com --token …` |
| Reverse (your PC is reachable) | `monapp --serve --no-listen --connect-to wss://my-pc:7777 --fingerprint …` | `monapp --wait-host 0.0.0.0:7777 --token …` |
| Relay (neither is reachable) | `monapp --serve --no-listen --relay wss://relay:8443 --relay-key …` | `monapp --relay wss://relay:8443 --room … --token …` |

The host prints its token, its certificate fingerprint and, with a relay, its
room. In reverse mode it is the waiting application that prints the fingerprint
to pin; it stays the same from one run to the next. The token may also come from the `CYEIP_TOKEN` environment variable. Run
`cyeip-relay --listen 0.0.0.0:8443 --key …` on any small public machine for the
relay mode.

### Google Colab

```bash
# Colab cells. The first build of the dependencies (vcpkg) takes several minutes.
!apt-get -qq install -y ninja-build clang
!git clone -q https://github.com/microsoft/vcpkg && ./vcpkg/bootstrap-vcpkg.sh -disableMetrics
%env VCPKG_ROOT=/content/vcpkg
!git clone -q https://github.com/<you>/monapp && cd monapp && cmake --preset linux-clang && cmake --build --preset linux-clang-release
# expose the host through a tunnel: no server of your own needed
!wget -q https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-linux-amd64 -O cloudflared && chmod +x cloudflared
!nohup ./monapp/build/linux-clang/Release/monapp --serve --listen 127.0.0.1:7777 --no-tls --token $TOKEN --machine gpu=T4 > host.log 2>&1 &
!./cloudflared tunnel --url http://127.0.0.1:7777    # prints https://xxxx.trycloudflare.com
```

## Security

- Every client needs the host's **access token**, compared in constant time.
- **TLS** everywhere except loopback; self-signed certificates are pinned by
  fingerprint, public ones are verified against the system roots. A host refuses
  to listen in clear on a non-loopback address without `--insecure`.
- Only capabilities registered with `provide` and not `Placement::localOnly` are
  exposed (`--expose` narrows the list). No code is ever sent or executed.
- Through a relay, sessions are **encrypted end to end** (X25519 + AES-256-GCM,
  keys bound to the token): the relay only sees ciphertext and cannot interpose.
- msgpack is validated before decoding (announced lengths must fit the message),
  then decoded into the declared types; malformed input is rejected. Fuzzing
  targets live in `fuzz/`. Files are stored on the host by content digest, never
  at a client path; sizes, clients and jobs are limited.
- A dropped connection does not lose running jobs: the host keeps the session
  60 s, the client reconnects and both sides replay what the other missed.

## Status

| Milestone | Content | State |
|---|---|---|
| M0 | CMake, presets, local check scripts | done |
| M1 | Core: capabilities, runtime, routing with fallback, jobs, JSON configuration | done |
| M2 | Protocol, host, peer, TLS and pinning, tokens, reconnection | done |
| M3 | Optional `llm.chat` + OpenAI-compatible adapter (OpenAI, Ollama, vLLM…) | done |
| M4 | Resources: upload by digest, host cache, produced files downloaded | done |
| M5 | Relay (`cyeip-relay`), reverse connection, `cyeip::cli` | done |
| M6 | Hardening: msgpack validation, fuzzing, resuming jobs after a drop, end-to-end encryption through the relay, resources in chunks | done |

Verified:

- Windows x64 with clang-cl and MSVC (`tools/check.ps1`);
- Linux x64, Ubuntu 24.04: the full `tools/check.sh` with Clang 18 and GCC 13,
  the tests under AddressSanitizer, LeakSanitizer and UBSan (`linux-asan`) and
  under ThreadSanitizer (`linux-tsan`), and both fuzzers (`linux-fuzz`, 25 million inputs, no crash).

**Not yet verified: macOS** — the code and presets target it, but
`tools/check.sh` has not been run on a Mac.

## Building

Requirements: CMake 3.25+, Ninja, a C++20 compiler (Clang reference, MSVC 2022,
GCC 12+) and [vcpkg](https://vcpkg.io) (`VCPKG_ROOT`), which provides
reflect-cpp, Boost.Beast and OpenSSL from `vcpkg.json`. On Windows, the vcpkg
bundled with Visual Studio 2022 is used automatically.

```powershell
.\tools\check.ps1                 # Windows: configure, build, test, module isolation, find_package
```

```sh
tools/check.sh                    # Linux, macOS
tools/check.sh -j 1               # one compile or link at a time (machines with 4 GB of RAM)
tools/check.sh -p linux-asan --skip-isolation --skip-package   # tests under ASan + UBSan
tools/check.sh -p linux-tsan --skip-isolation --skip-package   # tests under ThreadSanitizer
```

The project uses **no hosted CI**: run the check script before every commit.

Fuzzing (Clang): `cmake --preset windows-clang-fuzz` (or `linux-fuzz`, with
AddressSanitizer), `cmake --build --preset windows-clang-fuzz-release`, then run
`build/windows-clang-fuzz/fuzz/Release/cyeip-fuzz-frame -max_total_time=300` and
`cyeip-fuzz-codec`.

## Using CyEIP in an application

```cmake
set(CYEIP_MODULES "Core;Peer;Host;Cli" CACHE STRING "" FORCE)   # dependencies added automatically
add_subdirectory(external/CyEIP ${CMAKE_BINARY_DIR}/cyeip)
target_link_libraries(app PRIVATE CyEIP::CyEIP)
```

| Target | Content |
|---|---|
| `CyEIP::Core` | Runtime, capabilities, routing, jobs, resources, local provider, configuration |
| `CyEIP::Std` | Optional standard capabilities (`llm.chat`) |
| `CyEIP::Net` | Frames, WebSocket transport, TLS, relay client and server |
| `CyEIP::Peer` | `peer:<name>` provider (client side) |
| `CyEIP::Host` | Host mode (`--serve`) |
| `CyEIP::OpenAI` | `service:<name>` adapter for OpenAI-compatible APIs |
| `CyEIP::Cli` | Common command-line options, connection reports, host loop |
| `CyEIP::CyEIP` | Every enabled module, with `CYEIP_HAS_<MODULE>` defines |
| `cyeip-relay` | Relay executable |

`examples/demo` is a complete application (`cyeip-demo`) to try every mode.

## License

[MIT](LICENSE).
