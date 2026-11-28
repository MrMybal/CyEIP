---
id: api
title: Public API reference
description: Find the principal runtime, job, resource, peer and host entry points.
section: Reference
order: 11
revision: 2
kind: api
previous: cli
next: troubleshooting
---

## Runtime and contracts {#runtime}

Include `<cyeip/Runtime.h>`; link `CyEIP::Core`. The signatures below omit namespace qualifiers where the context is unambiguous. Headers remain the authoritative declaration source for overloads and defaults.

| Entry point | Inputs and result |
| --- | --- |
| `Runtime(RuntimeOptions options = {})` | Owns registry, local workers, providers and events |
| `declare<C>()` | Register a capability contract |
| `provide<C>(handler, ProvideOptions = {})` | Register a local handler returning `C::Result` or `Result<C::Result>` |
| `start<C>(C::Request, StartOptions = {})` | Return a typed `Job<C>` |
| `setRoute(const std::string&, RouteConfig)` | Set a capability or group route |
| `setDefaultRoute(RouteConfig)` | Set the default provider and fallback list |
| `resolve(std::string_view) const` | Return a selected provider label or empty string |
| `configure(const Config&)` / `configureFromFile(const std::filesystem::path&)` | Return `Result<void>` |
| `poll()` / `pollFor(std::chrono::milliseconds)` | Deliver events and return their count |
| `setDispatcher(std::function<void(std::function<void()>)>)` | Hand event closures to your loop |
| `onConnection(std::function<void(const ConnectionEvent&)>)` | Add a connection listener |

`RuntimeOptions` supplies application identity/version, worker count, work directory, log callback and secret resolver. `ProvideOptions` controls concurrency and exposure. `StartOptions` forces a provider or enables cancellation on handle drop.

## Job and handler interface {#job}

Include `<cyeip/Job.h>`. Only use a default-constructed job after checking `valid()`.

| Interface | Result or effect |
| --- | --- |
| `Job<C>::wait(milliseconds = milliseconds::max())` | `Result<C::Result>`; pumps events on this thread |
| `result() const` | `std::optional<Result<C::Result>>` |
| `state()`, `finished()`, `progress()`, `provider()`, `error()` | Observe delivered job state |
| `onChunk(fn)`, `onProgress(fn)`, `onDone(fn)` | Register application callbacks |
| `cancel()` | Request cancellation |
| `send(Input)` / `closeInput()` | Add stream input / terminate input |
| `takeChunks()` | Retrieve delivered, unhandled chunks |
| `Emitter<C>::chunk(Chunk)` / `progress(float, stage, message)` | Emit stream output / progress |
| `cancelled() const` / `nextInput()` | Observe cancellation / wait for stream input |
| `outputPath(const std::string&)` | Return a job-owned output path |

Input and chunk methods are constrained by the capability shape. See [jobs](doc:jobs) for thread and timeout semantics.

## Files and errors {#resources}

Include `<cyeip/Resource.h>` and `<cyeip/Error.h>`. `Resource::fromFile(path, mime)` returns `Result<Resource>`; `fromBytes(vector<char>, mime, name)` returns `Resource`. `readAll()`, bounded `read()` and `saveTo()` report errors as `Result` values. `digest()` returns the cached SHA-256 identifier, and `ref()` returns serializable metadata.

`Result<T>` has `ok()`, boolean conversion, `value()`, dereference/arrow and `error()`. Check success before accessing a value, and failure before accessing an error. `Error` contains `code`, `message`, `provider` and `describe()`.

## Deployment interfaces {#deployment}

| Include / target | Entry points |
| --- | --- |
| `<cyeip/Peer.h>` / `CyEIP::Peer` | `peer::addPeer(Runtime&, const std::string&, PeerOptions)` returns `Peer&`; `install(Runtime&)` enables JSON peers; `Peer::connect()`, `disconnect()`, `connection()` |
| `<cyeip/Host.h>` / `CyEIP::Host` | `host::Host(Runtime&, HostOptions)`; `start()` returns `Result<void>`; `run(const std::atomic<bool>* = nullptr)` blocks; `stop()`, `token()`, `room()`, `fingerprint()`, `describe()` |
| `<cyeip/adapters/OpenAI.h>` / `CyEIP::OpenAI` | `adapters::openai::addService(Runtime&, const std::string&, Options)` returns `Service&`; `install(Runtime&)` enables JSON services |
| `<cyeip/Cli.h>` / `CyEIP::Cli` | `cli::parse(argc, argv)` returns `Result<Options>`; `apply(Runtime&, const Options&)` returns `Result<void>`; `serve()` runs the host loop; `Reporter` prints events |

## Custom providers {#providers}

Include `<cyeip/Provider.h>`. A custom `Provider` implements `label()`, `status()`, `supports(const CapabilityBinding&)`, `start(std::shared_ptr<detail::JobCore>)` and `shutdown()`. Register it with `Runtime::addProvider()`. This advanced interface uses the library's job core bridge; keep application callbacks on the event queue and ensure shutdown releases asynchronous work. A custom provider does not require adding application capabilities to Core.
