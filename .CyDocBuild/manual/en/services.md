---
id: services
title: Connect a chat service
description: Route the optional llm.chat contract to an OpenAI-compatible endpoint.
section: Deployment
order: 9
revision: 2
parent: network
kind: guide
previous: network
next: cli
---

## Enable the adapter {#adapter}

Build `OpenAI`; it brings in `Std`, `Net` and `Core`. The provider implements `cyeip::llm::Chat`, a `serverStream` capability named `llm.chat`. This adapter calls an external HTTP API; it does not use the CyEIP peer protocol.

```cpp
cyeip::adapters::openai::Options options;
options.baseUrl = "http://localhost:11434/v1";
options.model = "llama3.2";
cyeip::adapters::openai::addService(runtime, "chat", options);
runtime.setRoute("llm.chat", {"service:chat", {}});
cyeip::llm::ChatRequest request;
request.messages = {{"user", "Explain this project briefly."}};
auto job = runtime.start<cyeip::llm::Chat>(request);
job.onChunk([](const cyeip::llm::ChatChunk& chunk) {
    std::fputs(chunk.text.c_str(), stdout);
});
auto result = job.wait();
```

The fragment assumes a runtime and the appropriate headers. Check `result` before using it. A service must already be running and the requested model must be available there.

## Try the demo {#demo}

With an OpenAI-compatible local endpoint configured separately:

```sh
cyeip-demo chat "Explain CyEIP" --service http://localhost:11434/v1 --model llama3.2
```

For an authenticated HTTPS endpoint, supply its key through an environment variable:

```sh
cyeip-demo chat "Hello" --service https://api.openai.com/v1 --model "$CHAT_MODEL" --api-key-env OPENAI_API_KEY
```

In PowerShell use `$env:CHAT_MODEL`. Set `CHAT_MODEL` to a model your endpoint offers and keep `OPENAI_API_KEY` outside source control. The model identifier is not selected or downloaded by CyEIP. Provider support and account settings determine availability.

## Request and output fields {#contract}

`ChatRequest::messages` holds role/content pairs. `params` contains model, temperature, topP, maxTokens and stop strings. An empty request model uses the adapter's configured model; zero maxTokens leaves the provider's default. `extra` holds provider-specific options as JSON text values or plain strings.

`ChatChunk::text` supplies incremental content. `ChatResult` contains the complete text, finish reason, model and token usage. Check the returned values rather than assuming every compatible service supplies identical accounting fields.

## Connection settings {#options}

`Options` provides `baseUrl`, `apiKey`, `model`, additional HTTP `headers`, `timeoutMs` (120000 by default), `caFile` and `insecureSkipVerify`. Use normal TLS verification for HTTPS services. Keep `insecureSkipVerify` for controlled tests. For JSON loading, install the adapter factory before calling `configureFromFile()` and use `apiKey: "env:OPENAI_API_KEY"`.

The adapter covers the declared text chat contract. It does not provide a model runtime, a general-purpose API client or an arbitrary capability-to-service conversion.
