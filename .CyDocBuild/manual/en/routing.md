---
id: routing
title: Routing and JSON configuration
description: Select providers, define fallback routes and resolve secrets from the environment.
section: Development
order: 6
revision: 2
parent: integration
kind: guide
previous: resources
next: engine-integration
---

## Select a provider {#selection}

Provider labels are `local`, `peer:<name>` and `service:<name>`. `setRoute(name, route)` assigns a capability or group route; `setDefaultRoute(route)` handles the remaining capabilities. A capability-specific route wins over its configured group route, which wins over the default.

```cpp
runtime.setRoute("myapp.add", {"peer:workstation", {"local"}});
auto job = runtime.start<Add>({20, 22});
auto local = runtime.start<Add>({20, 22}, {.provider = "local"});
```

An explicit `StartOptions::provider` bypasses configured routes and their fallback list; placement restrictions still apply. `resolve(name)` returns the currently usable provider label, or an empty string. It is a selection snapshot, not a promise that a network connection will stay available.

## Configure from a file {#json}

Install provider factories before loading their sections: `peer::install(runtime)` for peers, `adapters::openai::install(runtime)` for services, or `installAll(runtime)` with the umbrella target. Check the `Result<void>` returned by `configureFromFile()`.

```json
{
  "cyeip": 1,
  "peers": {
    "workstation": {
      "url": "wss://host.example.com:7777",
      "token": "env:CYEIP_TOKEN"
    }
  },
  "services": {
    "chat": {
      "adapter": "openai",
      "baseUrl": "http://localhost:11434/v1",
      "model": "llama3.2"
    }
  },
  "capabilities": {
    "myapp.add": { "provider": "peer:workstation", "fallback": ["local"] },
    "llm.chat": { "provider": "service:chat", "fallback": [] }
  },
  "default": { "provider": "local", "fallback": [] }
}
```

Use your actual host and a trusted CA or pinned certificate. `host.example.com` is illustrative. Add a `fingerprint` field for your self-signed host. Store the file as `cyeip.local.json` when it contains local settings; the repository ignores that filename. Supply credentials through environment references rather than committing values.

The `groups` object maps group names to arrays of capability names. Route that group by putting its name in `capabilities`. `Config::parse()`, `load()` and `toJson()` support applications that manage configuration themselves. Loading a configuration replaces the runtime's route and group tables.

## Know when fallback occurs {#fallback}

Routing tries candidates in order, skipping absent or unsupported providers. Before a job has emitted progress or chunks, these error codes permit a later candidate: `unavailable`, `notFound`, `versionMismatch`, `unauthenticated`, `permissionDenied`, `resourceExhausted`, `connectionLost`.

Once progress or chunks have been emitted, failure ends the job instead of silently restarting it on another engine. `providerError`, `invalidArgument`, `timeout`, `cancelled` and `internal` do not trigger fallback. Design side effects carefully: absence of an emitted event does not prove that an engine has performed no work.

CLI peer options install a default peer route with local fallback. For behavior that must fail if the host is unavailable, configure a route with an empty fallback list through your application or JSON configuration.

## Resolve credentials {#secrets}

The default secret resolver reads `env:VARIABLE`; missing variables produce no value. Literal strings pass through. A custom `RuntimeOptions::secretResolver` can bridge your application's credential store. Secret resolution is an application responsibility; the JSON file is not an encrypted vault.
