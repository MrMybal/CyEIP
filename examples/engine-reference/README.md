# AI and compute integration reference

[English](README.md) · [Français](README.fr.md)

This MIT-licensed application demonstrates the implementation guide's boundary between an existing engine, typed CyEIP handlers and caller code. Read the [complete implementation guide](../../Documentation/Documentation.html#/en/engine-integration).

- `TextEngine` is an explicitly named `demo-text` echo engine. Replace it and its handler translation with your model SDK; it is not an AI model.
- `NumericEngine` reads whitespace-separated finite numbers, multiplies them by a gain, writes the transformed samples and returns their root mean square (RMS).
- Both handlers share one device mutex and have per-capability concurrency 1. This illustrates serialization; an SDK with thread affinity needs its own engine thread/scheduler.
- The same executable runs locally or as a peer/host. The optional service configuration routes `llm.chat` to an existing model server.

Build with Cli and OpenAI enabled. From the checkout root:

```powershell
.\tools\check.ps1
$engine = (Resolve-Path '.\build\windows-clang\examples\Debug\cyeip-engine-reference.exe').Path
& $engine chat 'Hello from my application'
'1 2 3 4' | Set-Content .\build\samples.txt
& $engine compute .\build\samples.txt .\build\result.txt 2
```

Linux: use `tools/check.sh` and `build/linux-clang/examples/Debug/cyeip-engine-reference`. The transformed result is `2`, `4`, `6`, `8`; RMS is approximately `5.47722557505`.

Host mode: `cyeip-engine-reference --serve --listen 0.0.0.0:7777`. Set the printed token in the client's `CYEIP_TOKEN` environment variable and pass the host certificate fingerprint to `--fingerprint`. See the manual for complete TLS and loopback instructions. Output reports the actual provider, distinguishing remote execution from local fallback.

To use a model server, adjust [service.example.json](service.example.json), then run `cyeip-engine-reference --cyeip-config examples/engine-reference/service.example.json chat "Hello"`. The example endpoint and model must already exist; CyEIP installs neither. An authenticated service can use `"apiKey": "env:MYAPP_API_KEY"`.

Adapt the capability namespace, application ID, request validation, model catalog, engine adapters and device scheduler to your application. Keep raw engine objects and GPU handles outside request/result types. Keep GUI updates in callbacks delivered by `Runtime::poll()` or the application's dispatcher.
