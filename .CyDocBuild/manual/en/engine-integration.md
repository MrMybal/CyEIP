---
id: engine-integration
title: Integrate AI and compute engines
description: Adapt an existing application's engines once, then run them locally, on a host or through a service.
section: Development
order: 7
revision: 2
parent: integration
kind: guide
previous: routing
next: network
---

## 1. Start from your existing engine {#scope}

**Shortest path:** complete [local setup](doc:engine-integration#dependencies), [handler registration](doc:engine-integration#handlers), [UI delivery](doc:engine-integration#ui) and the [reference run](doc:engine-integration#reference). Then choose [peer execution](doc:engine-integration#remote) or an [existing model API](doc:engine-integration#services). The model/GPU and file sections apply before deploying either engine.

This guide targets applications integrating the current C++20 CyEIP library. Keep your existing inference, rendering, simulation, audio or numeric engine. Wrap its operations in typed capabilities, then let the application choose their execution provider.

The migration is incremental: first make one operation work locally through CyEIP, connect it to the UI, then enable host mode and optional services. CyEIP does not load model weights, install GPU drivers, distribute your SDK or automatically provision the remote machine.

Python, C#, JavaScript and other applications need an application-owned native binding or C++ helper process; this repository does not supply those language bindings. CyTransport is not required by the current implementation; these instructions use the existing WebSocket transport.

## 2. Separate contracts, engines and UI {#architecture}

```diagram
{"type":"flow","title":"Keep the application engine behind a capability","nodes":[{"id":"ui","label":"UI / application state","x":0,"y":140,"width":230},{"id":"runtime","label":"Runtime + typed jobs","x":270,"y":140,"width":230},{"id":"local","label":"Existing local engine","x":550,"y":0,"width":230},{"id":"host","label":"Same application: host","x":550,"y":140,"width":230},{"id":"api","label":"Compatible service","x":550,"y":280,"width":230}],"edges":[{"from":"ui","to":"runtime"},{"from":"runtime","to":"local"},{"from":"runtime","to":"host"},{"from":"runtime","to":"api"}],"description":"UI state stays on the application thread; engine work runs behind typed jobs."}
```

| Application area | Responsibility |
| --- | --- |
| `app/capabilities/` | Stable request/result structs and capability names |
| `app/engines/` | Your model SDK, GPU contexts, model cache and compute implementation |
| `app/integration/` | Register handlers and translate SDK events into CyEIP events |
| `app/ui/` | Start/cancel jobs and display delivered state |
| `main.cpp` | Parse options, construct the runtime, choose GUI or host mode |

Do not put your application's capabilities in CyEIP Core. Keep engine APIs independent of network types where practical: an engine can receive application values and ordinary progress/token/cancellation callbacks. The integration layer translates them to an `Emitter`.

## 3. Link the required modules {#dependencies}

For local engines, peers, host mode and an optional OpenAI-compatible service:

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyApplication LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CYEIP_MODULES "Core;Std;Cli;OpenAI" CACHE STRING "" FORCE)
add_subdirectory(external/CyEIP)
add_executable(myapp app/main.cpp)
target_link_libraries(myapp PRIVATE CyEIP::CyEIP)
```

The parent application must configure vcpkg or otherwise provide CyEIP's dependencies before adding the subdirectory. Also link your own engine's existing targets; CyEIP does not supply that SDK. The [integration guide](doc:integration#package) covers installed packages.

| Requirement | Modules |
| --- | --- |
| Local custom computation | Core |
| Shared text chat contract | Std, which brings Core |
| Peer/host with common command-line options | Cli, which brings Peer, Host, Net and Core |
| OpenAI-compatible HTTP chat | OpenAI, which brings Std, Net and Core |

The complete reference application in `examples/engine-reference/main.cpp` builds as `cyeip-engine-reference` when Cli and OpenAI are enabled. It includes a real numeric transform and a clearly identified `demo-text` echo engine. The latter is a replacement point for your SDK, not an AI model.

## 4. Define one capability per operation {#contracts}

Use `cyeip::llm::Chat` if your text model fits the existing messages/parameters/text-chunks contract. Your local implementation and the service adapter can then handle the same caller request. Your real adapter must translate conversation roles, model selection and the supported generation parameters faithfully; the echo example deliberately does not implement a model's conversation or sampling behavior.

For image generation, transcription, simulation or other operations, declare application-owned contracts. The reference numeric operation uses:

```cpp
struct TransformRequest {
    cyeip::Resource samples;
    double gain = 1.0;
};
struct TransformResult {
    std::uint64_t samples = 0;
    double rms = 0;
    cyeip::Resource output;
};
struct Transform {
    static constexpr std::string_view name = "engine-reference.transform";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = TransformRequest;
    using Result = TransformResult;
};
```

Use `serverStream` and a `Chunk` type for generated tokens, intermediate images or solver snapshots. A unary job can still report progress. Use `clientStream` or `bidiStream` only when inputs continue arriving after startup; close input explicitly. See [capability shapes](doc:capabilities#shapes).

Transmit model IDs, parameters, seeds and resource references. Do not transmit engine objects, pointers, GPU handles or the caller's model-cache paths. On each host, map approved model IDs to its own installed weights. Contract major versions must agree; compatible contracts alone do not guarantee identical model weights, engine versions or numerical results.

## 5. Register the engine without changing the caller {#handlers}

Create one runtime for the application's lifetime. Register handlers at startup before accepting jobs. `provide<C>()` calls your handler on a local worker, whether the request originated locally or arrived through a host.

The reference's `installEngines()` captures a shared engine owner in each handler and sets `ProvideOptions::concurrency` to 1. Its two handlers share a device mutex. They translate SDK-style callbacks into `out.chunk()`, `out.progress()` and `out.cancelled()`, returning `Result<T>` for expected errors.

| Existing engine behavior | Integration action |
| --- | --- |
| Produces a token or a result fragment | `out.chunk(typedChunk)` for a streaming contract |
| Reports progress | `out.progress(fraction, stage, message)`; use a negative fraction when unknown |
| Supports cancellation | Query `out.cancelled()` and call the SDK's stop mechanism |
| Produces a file | Use `out.outputPath()`, close/flush the writer, return a `Resource` |
| Rejects a request | Return a normalized `cyeip::Error` |

Keep SDK callbacks synchronous within the handler, or wait on the worker until asynchronous SDK work has fully stopped. Never retain a reference to the handler's `Emitter` after the handler returns. If callbacks happen on SDK threads, synchronize your SDK-side state and finish those callbacks before returning.

## 6. Manage model and GPU lifetime explicitly {#models}

**Load once, reuse, release at shutdown.** Keep the model cache and device scheduler in your engine owner, not in a per-request temporary. Prefer lazy loading on the first local job so a client configured for remote execution does not allocate model memory unnecessarily. Validate and load the requested model on the machine that executes the job.

`ProvideOptions::concurrency = 1` limits one capability, not the whole GPU. Two capabilities can still run together. Share a device limiter or scheduler across all capabilities using that device. The example mutex illustrates serialization for thread-independent engines; it is not a complete GPU scheduler.

If your SDK requires a particular thread/context, initialize and execute it on that dedicated engine thread. A mutex does not create thread affinity. Use a cancellation-aware queue and check cancellation while waiting for admission. Limit outstanding UI requests; CyEIP's local worker count and per-capability concurrency are not VRAM budgets or automatic memory admission control.

Only return from an inference handler once its result is valid for CPU serialization: synchronize GPU work as required by your SDK and copy outputs into owned values/resources. CyEIP does not automatically synchronize your GPU stream.

Rate-limit high-frequency progress notifications and batch very small chunks in your adapter. A slow interface or connection should not accumulate an ever-growing backlog of preview events.

## 7. Keep the UI responsive {#ui}

Replace a blocking engine call from a button handler with a retained job. Poll the runtime once per frame on the UI thread. The following framework-independent state/controller can be used by ImGui, CyUI or another C++ event loop:

```cpp
struct ChatView {
    std::optional<cyeip::Job<cyeip::llm::Chat>> job;
    std::string text;
    std::string error;
};

void startChat(cyeip::Runtime& runtime, const std::shared_ptr<ChatView>& view,
               std::string prompt) {
    if (view->job && !view->job->finished())
        return;
    view->text.clear();
    view->error.clear();
    cyeip::llm::ChatRequest request;
    request.messages = {{"user", std::move(prompt)}};
    cyeip::StartOptions options;
    options.cancelOnDrop = true;
    auto job = runtime.start<cyeip::llm::Chat>(request, options);
    std::weak_ptr<ChatView> weak = view;
    job.onChunk([weak](const cyeip::llm::ChatChunk& chunk) {
        if (auto state = weak.lock())
            state->text += chunk.text;
    });
    job.onDone([weak](const cyeip::Result<cyeip::llm::ChatResult>& result) {
        if (auto state = weak.lock()) {
            if (result)
                state->text = result->text;
            else
                state->error = result.error().describe();
        }
    });
    view->job = std::move(job);
}
```

Include the relevant CyEIP headers plus `<memory>`, `<optional>` and `<string>`. Your frame calls `runtime.poll()` and renders `view->text`, `view->error` and the job's `progress()`. A Cancel button calls `view->job->cancel()` when a job exists. Keep UI state on the application thread and capture it weakly in callbacks.

Do not call `wait()` from a UI frame. `wait(timeout)` is appropriate for CLI workflows; an expired wait does not cancel the job. A dispatcher must post the supplied closure onto the application's thread rather than executing it inline on a network or SDK thread. Cancellation remains cooperative; a blocking SDK operation that offers no stop mechanism cannot be forcibly interrupted by CyEIP.

## 8. Handle heavy inputs and output files {#resources}

Wrap input files with `Resource::fromFile()` and check its result. Keep input content available until consumed. A resource in a typed request is uploaded to the executing peer as needed. Its path on the host can differ from its original client path.

If an engine needs a filename, use the resource's `localPath()` when present; otherwise materialize a memory resource with `saveTo()` under the job's work directory. Do not assume every resource is a disk file. The reference handler implements both cases.

Write outputs under `out.outputPath("transformed.txt")` using application-controlled filenames. The client receives the result resource after download, then chooses its own destination with `saveTo()`. Never use a client-supplied destination path as a host filesystem path. Preserve wanted outputs before temporary storage is cleaned up.

If you set `RuntimeOptions::workDirectory`, give each runtime a dedicated disposable scratch directory. The current runtime recursively removes that directory on destruction. Never point it at a model cache, a project/document directory or permanent output storage; save retained results outside it.

Stream large files through bounded buffers. Avoid encoding a large dataset or model weights into an ordinary request vector simply because the types are serializable. CyEIP's default frame limit is 16 MiB; the host defaults to 4 GiB per uploaded resource and a 16 GiB cache. Your application must choose practical limits for its workload and storage.

## 9. Run the reference locally {#reference}

From the CyEIP checkout, build with the normal local script. On Windows:

```powershell
.\tools\check.ps1
$engine = (Resolve-Path '.\build\windows-clang\examples\Debug\cyeip-engine-reference.exe').Path
& $engine chat 'Hello from my application'
'1 2 3 4' | Set-Content .\build\samples.txt
& $engine compute .\build\samples.txt .\build\transformed.txt 2
```

On Linux, run `tools/check.sh`; the Debug executable is `build/linux-clang/examples/Debug/cyeip-engine-reference`. The transformed file contains `2`, `4`, `6`, `8`; the summary reports four samples, RMS approximately `5.47722557505` and provider `local`. Chat prints a `Demo engine:` reply, explicitly identifying the SDK replacement point.

To adapt this application, replace `TextEngine`/`NumericEngine` and their handler translations with your engines, choose your own app ID and capability namespace, then keep the caller's `start()` interface. Do not describe the echo implementation as inference.

## 10. Run the same application on a heavy host {#remote}

Start host mode before initializing your GUI. Register the same contracts and engine handlers, install provider factories, apply configuration, then call `cli::serve()` when `--serve` was requested. The reference's `main()` provides the complete ordering, including error checks and connection reporting.

Deploy compatible builds, SDKs, drivers and model weights on the host. The client and host must have the same `appId`; request model IDs must resolve to approved host-side installations.

With the reference executable available as `cyeip-engine-reference`, start on the host:

```sh
cyeip-engine-reference --serve --listen 0.0.0.0:7777 --expose llm.chat,engine-reference.transform
```

The host prints its token and certificate fingerprint. On a Windows client, using its own `$engine` path:

```powershell
$peerUrl = Read-Host 'Host URL, including wss:// and port'
$env:CYEIP_TOKEN = Read-Host 'Host access token'
$env:CYEIP_HOST_FINGERPRINT = Read-Host 'Host certificate fingerprint'
& $engine --remote $peerUrl --fingerprint $env:CYEIP_HOST_FINGERPRINT compute .\build\samples.txt .\build\remote-result.txt 2
```

Inspect the reported provider: `peer:remote` confirms remote execution. The CLI route falls back to the local engine when permitted; success alone does not prove the host ran the job. The [network guide](doc:network) covers loopback, reverse connections, tunnels and the relay. For a notebook, build and deploy your application there; a tunnel only provides connectivity.

## 11. Use an existing model server {#services}

When your model is already served through a compatible HTTP chat API, use the OpenAI adapter rather than writing a CyEIP peer wrapper for that service. It handles `llm.chat`, not your custom numeric/image capability automatically.

The reference installs all enabled provider factories before configuration. Edit `examples/engine-reference/service.example.json` to select an endpoint and a model already installed on it, then:

```powershell
& $engine --cyeip-config .\examples\engine-reference\service.example.json chat 'Hello through the model server'
```

The supplied example targets a separately running local API at `http://localhost:11434/v1`, with model `llama3.2`; neither server nor model is installed by CyEIP. For an authenticated endpoint, add `"apiKey": "env:MYAPP_API_KEY"` and use HTTPS outside a trusted local setup. The [service guide](doc:services) documents options and request/result fields.

## 12. Make routing a user-visible application choice {#routing}

Suggested execution choices in your settings are Local, Peer and Service, with a separate fallback policy. Persist provider labels and nonsecret settings in your application's configuration; keep tokens/keys in its secret resolver or environment. Display the provider actually used, including fallback.

```cpp
runtime.setRoute("llm.chat", {"peer:workstation", {"service:chat", "local"}});
runtime.setRoute("engine-reference.transform", {"peer:workstation", {"local"}});
```

This fragment assumes that the named providers have already been registered. For strictly local work, force `{.provider = "local"}` on `start()`. For a remote-only request, force the peer provider or use a route without local fallback. Let users decide whether data may leave their machine and whether a paid service is an acceptable fallback.

Fallback is limited: it can occur only for eligible errors before the job has emitted progress/chunks. It does not silently migrate a partially generated answer or partially completed calculation. Preflight unavailable engines before emitting progress when fallback is desired. `providerError` does not trigger fallback. See [exact rules](doc:routing#fallback).

## 13. Prepare the application's production boundary {#production}

- Validate request values, dimensions, model IDs, resource sizes and output names before invoking the SDK. Use allowlisted model IDs rather than remote file paths or commands.
- Expose only intended capabilities. Mark settings, credential operations and other local-only work with `Placement::localOnly` or register private handlers with `expose = false`.
- Treat TLS identity and the host token as separate from application authorization. Retain token checks, capability exposure and quotas.
- Keep application-level request IDs and deduplication for operations with external side effects. Capability `idempotent` metadata does not implement exactly-once execution.
- On close, stop accepting new UI jobs, cancel retained jobs, keep pumping events until handlers stop, then destroy the runtime and release engine resources. Runtime destruction may wait for active workers; it cannot interrupt an uncooperative SDK call.
- Reconnection can resume jobs only within the live host's configured grace period. A host restart is not durable job recovery.
- Retain your engine and model licenses when distributing the application. CyEIP's MIT license does not change those terms.

## 14. Validate the integration in stages {#validation}

For your application, exercise local inference/computation, a slow engine, cancellation, an invalid model/input, unavailable peers, wrong tokens and the intended fallback behavior. Confirm that callbacks update the UI only while the application thread polls or dispatches them. Test two capabilities sharing one device and closing the application while work is active.

For file jobs, compare the saved local and remote outputs, check large inputs against configured limits and preserve output files at the caller's chosen location. Confirm that a strict remote route cannot silently use local execution. Test real SDK cancellation and GPU thread/context requirements on the target hardware; the generic reference does not establish compatibility with your SDK.

Your first milestone is one existing engine operation running through `Runtime::start<C>()` with the same result as before. Add remote execution only after that local path and its UI lifecycle are correct.
