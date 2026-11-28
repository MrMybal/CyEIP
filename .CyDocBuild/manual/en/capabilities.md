---
id: capabilities
title: Declare capabilities
description: Define reflected contracts, stream shapes, versions and exposure rules.
section: Development
order: 3
revision: 2
parent: integration
kind: guide
previous: integration
next: jobs
---

## A contract belongs to the application {#contract}

Include `<cyeip/Capability.h>` or your selected module's headers. A capability traits type declares `name`, `version`, `shape`, `Request` and `Result`. Payloads are aggregate structs serialized by field name with reflect-cpp. Use stable, application-scoped names such as `myapp.add`; both ends must implement compatible data contracts.

`Runtime::declare<C>()` registers a contract without a local implementation. `provide<C>()` both declares it and registers a handler. `start<C>()` also declares its contract before routing, which is useful for a client with no local implementation.

## Choose the stream shape {#shapes}

| Shape | Request and additional inputs | Chunks and final result | Extra type aliases |
| --- | --- | --- | --- |
| `unary` | One request | One result | None |
| `serverStream` | One request | Chunks, then result | `Chunk` |
| `clientStream` | Request, then inputs | One result | `Input` |
| `bidiStream` | Request, then inputs | Chunks, then result | `Input`, `Chunk` |

Only declare `Input` and `Chunk` when the shape requires them. The capability concept checks this pairing. `Emitter<C>::chunk()` and `Job<C>::onChunk()` are available for chunk-producing shapes; `send()`, `closeInput()` and `nextInput()` are available for input-consuming shapes.

## Placement and exposure {#placement}

`Placement::any` is the default. `localOnly` prevents both remote execution and host exposure. `remoteOnly` filters the local provider out of routing.

```cpp
static constexpr cyeip::Placement placement = cyeip::Placement::localOnly;
```

Pass `ProvideOptions{.expose = false}` to keep a local implementation private without changing the capability's placement. A host exposes eligible registered handlers; `HostOptions::expose` or `--expose` can narrow that list further. An empty exposure list means all eligible capabilities, not none.

## Versions and implementation ownership {#versions}

`Version` has major and minor fields; capability major versions must agree. The peer handshake also checks the protocol and application identity. Keep `RuntimeOptions::appId` consistent between instances of the same application and change a contract's major version for incompatible changes.

A handler returns either `C::Result` or `cyeip::Result<C::Result>`. Set `ProvideOptions::concurrency` to limit simultaneous jobs for a capability; zero means the worker pool provides the limit. Synchronize access to your engine when its implementation is not thread-safe.

An optional `idempotent` flag is contract metadata. Do not treat it as an exactly-once guarantee or automatic retry policy. [Routing and fallback](doc:routing#fallback) describe the actual retry boundaries.
