---
id: troubleshooting
title: Troubleshooting and limits
description: Diagnose connection, routing, callback and build problems.
section: Reference
order: 12
revision: 2
kind: guide
previous: api
next: license
---

## Diagnose the provider first {#diagnosis}

Run `cyeip-demo status` with the same peer/configuration options, or inspect `Runtime::resolve()`, `status()`, `providers()` and connection events. Add `--verbose` to see intermediate transitions. A successful command can have used local fallback; inspect its provider label before assuming the remote host ran it.

| Symptom | Check and remedy | Success signal |
| --- | --- | --- |
| Job runs locally | Confirm the host is running, its URL/token and exposed contract. Inspect fallback; [force a provider](doc:routing#selection) for a strict check. | `job.provider()` or the CLI summary reports the intended peer. |
| `unauthenticated` | Set the same host token on both ends and check that environment references resolve. | Connection is ready and the job runs on the peer. |
| TLS verification failure | Pin the certificate of the dialed endpoint: the host in direct mode, waiting client in reverse mode, relay in relay mode. Verify it against that endpoint's output. | TLS connects without disabling verification. |
| `permissionDenied` | Match `appId` and expose the capability on the host; keep local-only operations local. | The intended remote contract is available. |
| `versionMismatch` | Deploy compatible protocol and capability major versions on both ends. | The contract is accepted by the peer. |
| `resourceExhausted` | Inspect the specific client/job/frame/resource/cache limit and available disk/memory. Reduce the workload or adjust the relevant [host limit](doc:resources#limits). | A workload within the configured budget completes. |
| Interface receives no callbacks | Call `poll()` on the application thread or post events through its dispatcher. See [events](doc:jobs#events). | Chunk, progress and completion callbacks update the interface. |
| Wait returns `timeout` but work continues | Call `cancel()` when stopping is intended; make the engine check cancellation. | The handler stops and the job finishes; a timed wait alone does not stop it. |
| JSON peer/service is not found | Install the corresponding provider factory before applying configuration and check its returned error. | The provider appears in `providers()` and is selectable. |
| Model cache or result files disappear | Give `workDirectory` a dedicated disposable directory; keep weights and retained results elsewhere. See [engine files](doc:engine-integration#resources). | Closing the runtime preserves the separately stored files. |

## Build problems {#build}

Start with the first compiler/configuration error, rather than the last failed target. **Expected result:** the local check script completes and the installed `find_package` consumer runs.

Use `tools/check.ps1` on Windows to obtain the correct Visual Studio compiler environment and bundled vcpkg. Keep dependency and application builds on compatible MSVC toolsets. On Linux, reduce parallelism with `tools/check.sh -j 1` when memory is limited. If your own code includes Boost alongside CyEIP implementation code, keep Asio/Beast configuration definitions consistent; mixed definitions can violate the one-definition rule.

For an installed package, retain the vcpkg toolchain and make `CMAKE_PREFIX_PATH` point to the install prefix. Module dependencies are added automatically, but disabling a module removes its implementation and target from that build.

## Operational limits {#limits}

CyEIP 0.1.0 is in development. macOS has a preset but is not yet verified. A model, engine, GPU driver, notebook environment, public relay and tunnel are deployment responsibilities outside the library.

Reconnection and replay are bounded by the host's session grace period, 60 seconds by default. Restarting the host does not recover jobs from durable storage. Fallback is not an exactly-once transaction guarantee. Cancellation is cooperative for application handlers.

The OpenAI-compatible adapter handles the optional text chat contract, not every endpoint-specific feature. Host resource quotas do not reserve machine capacity. Do not treat a cache or temporary job directory as permanent output storage.

## Report a reproducible problem {#report}

Record the CyEIP version, platform/compiler, enabled modules, connection mode and a minimal capability/configuration reproducer. Remove tokens, private keys, personal paths and identifying machine output from material you share. The source tree's development instructions explain local verification; no hosted CI is required.
