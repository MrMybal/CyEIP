---
id: jobs
title: Jobs, streaming and events
description: Deliver events on your application thread, cancel work and exchange stream inputs.
section: Development
order: 4
revision: 2
parent: capabilities
kind: guide
previous: capabilities
next: resources
---

## Drive the event queue {#events}

`Runtime::start<C>(request)` returns a copyable `Job<C>`. Network work runs on the network I/O thread; local handlers run on a worker pool. Application callbacks and delivered state changes are queued. Call `runtime.poll()` from your UI frame or event loop, or supply a dispatcher with `setDispatcher()` that posts closures onto that loop.

For a command-line application, `job.wait()` drains queued events on its calling thread until the job ends. It can therefore execute application callbacks. `pollFor(duration)` waits for events and drains them, which is useful in a custom CLI loop. Never block the network thread or call a long `wait()` from a UI frame.

```cpp
auto job = runtime.start<MyStream>(request);
job.onChunk([](const MyStream::Chunk& chunk) { showText(chunk.text); });
job.onProgress([](const cyeip::Progress& p) { updateProgress(p.fraction); });
// In each application frame:
runtime.poll();
if (job.finished()) {
    auto outcome = job.result();
    if (outcome && *outcome) { /* use outcome->value() */ }
}
```

`MyStream`, `showText` and `updateProgress` stand for your contract and UI functions. The [integration example](doc:integration#example) is a complete buildable program.

```diagram
{"type":"sequence","title":"Deliver a streamed job","description":"Workers produce events; the application loop delivers callbacks.","actors":[{"id":"app","label":"Application / UI"},{"id":"runtime","label":"Runtime"},{"id":"worker","label":"Local engine"}],"messages":[{"from":"app","to":"runtime","label":"start<C>()"},{"from":"runtime","to":"worker","label":"provide<C>() handler"},{"from":"worker","to":"runtime","label":"chunk / progress","reply":true},{"from":"app","to":"runtime","label":"poll()"},{"from":"runtime","to":"app","label":"onChunk / onProgress","reply":true},{"from":"worker","to":"runtime","label":"Result<T>","reply":true},{"from":"app","to":"runtime","label":"poll()"},{"from":"runtime","to":"app","label":"onDone","reply":true}]}
```

## Read results and state {#results}

States are `pending`, `preparing`, `running`, `completed`, `failed` and `cancelled`. `result()` returns no value before completion, then an optional containing `Result<C::Result>`. Check both layers. `error()` exposes an optional normalized error; `provider()` reports the selected label.

`onDone()` receives the outcome. `onProgress()` receives a fraction, stage and message; a negative fraction means unknown progress. For chunk streams, `takeChunks()` retrieves chunks delivered by polling when no chunk callback was installed.

`wait(timeout)` returns a `timeout` error if the wait expires; it does not itself request cancellation. Keep the job if you intend to observe its eventual completion, or call `cancel()` explicitly.

## Cooperate with cancellation {#cancel}

The caller invokes `job.cancel()`. A local handler should regularly check `out.cancelled()` and release application resources promptly. Cancellation cannot forcibly interrupt an arbitrary engine function. `StartOptions::cancelOnDrop` defaults to false; set it to true to request cancellation when the last associated handle guard is destroyed.

## Send stream inputs {#inputs}

For `clientStream` and `bidiStream`, call `job.send(input)` and check its boolean return. Call `closeInput()` when no more inputs will be sent. The handler consumes inputs with `out.nextInput()`, which blocks a worker until an input arrives, input closes or cancellation occurs. An empty optional terminates that loop. Chunks and progress use `out.chunk()` and `out.progress()`.
