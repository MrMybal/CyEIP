---
id: troubleshooting
title: Troubleshooting and limits
description: Diagnose connection, routing, callback and build problems.
section: Deployment
parent: network
order: 23
revision: 1
---

## Diagnose the provider first {#diagnosis}

Run `cyeip-demo status` with the same peer/configuration options, or inspect `Runtime::resolve()`, `status()`, `providers()` and connection events. Add `--verbose` to see intermediate transitions. A successful command can have used local fallback; inspect its provider label before assuming the remote host ran it.

| Symptom | What to inspect |
| --- | --- |
| Job runs locally | Peer unavailable, contract not exposed, or connection setup exceeded `connectWaitMs`; inspect the configured fallback |
| `unauthenticated` | Client and host tokens differ, or an environment variable is missing |
| TLS verification failure | Pin the certificate of the endpoint being dialed; reverse mode pins the waiting client, relay mode pins the relay |
| `permissionDenied` | Application identity differs or the requested capability is not exposed |
| `versionMismatch` | Protocol or capability major versions differ |
| `resourceExhausted` | Client/job/frame/resource/cache limits, available disk and memory |
| Interface does not receive callbacks | Call `poll()` from the application loop or install a dispatcher |
| Wait returns `timeout` but work continues | A timed wait does not cancel; call `cancel()` if required |
| JSON peer/service is not found | Install the appropriate provider factory before loading configuration |

## Build problems {#build}

Use `tools/check.ps1` on Windows to obtain the correct Visual Studio compiler environment and bundled vcpkg. Keep dependency and application builds on compatible MSVC toolsets. On Linux, reduce parallelism with `tools/check.sh -j 1` when memory is limited. If your own code includes Boost alongside CyEIP implementation code, keep Asio/Beast configuration definitions consistent; mixed definitions can violate the one-definition rule.

For an installed package, retain the vcpkg toolchain and make `CMAKE_PREFIX_PATH` point to the install prefix. Module dependencies are added automatically, but disabling a module removes its implementation and target from that build.

## Operational limits {#limits}

CyEIP 0.1.0 is in development. macOS has a preset but is not yet verified. A model, engine, GPU driver, notebook environment, public relay and tunnel are deployment responsibilities outside the library.

Reconnection and replay are bounded by the host's session grace period, 60 seconds by default. Restarting the host does not recover jobs from durable storage. Fallback is not an exactly-once transaction guarantee. Cancellation is cooperative for application handlers.

The OpenAI-compatible adapter handles the optional text chat contract, not every endpoint-specific feature. Host resource quotas do not reserve machine capacity. Do not treat a cache or temporary job directory as permanent output storage.

## Report a reproducible problem {#report}

Record the CyEIP version, platform/compiler, enabled modules, connection mode and a minimal capability/configuration reproducer. Remove tokens, private keys, personal paths and identifying machine output from material you share. The source tree's development instructions explain local verification; no hosted CI is required.
