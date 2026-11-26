---
id: overview
title: CyEIP at a glance
description: Choose where an application's capabilities run without changing its calling code.
section: Start
order: 0
revision: 1
---

## One application, several engines {#purpose}

CyEIP (Cy External Interface Protocol) is a C++20 library under the MIT license. An application declares typed capabilities and can execute them in its own process, on another instance of the same application, or through a service adapter. The caller keeps the same `Runtime::start<C>()` and `Job<C>` interface.

The local engine remains the default. A peer is your application running in host mode; it is not a server that accepts arbitrary code. An external service implements a known contract through an adapter. The optional OpenAI adapter supports the `llm.chat` contract from `Std`.

```diagram
{"type":"flow","title":"Choose an execution provider","nodes":[{"id":"app","label":"Application / Job<C>","x":0,"y":100},{"id":"route","label":"Runtime routing","x":240,"y":100},{"id":"local","label":"Local engine","x":480,"y":0},{"id":"peer","label":"Same application: host","x":480,"y":100},{"id":"service","label":"External service adapter","x":480,"y":200}],"edges":[{"from":"app","to":"route"},{"from":"route","to":"local"},{"from":"route","to":"peer"},{"from":"route","to":"service"}]}
```

## Find your starting point {#start}

| Goal | Read |
| --- | --- |
| Build CyEIP and try the demonstration | [Quickstart](doc:quickstart) |
| Add the library to a CMake application | [Integration](doc:integration) |
| Define your own contracts | [Capabilities](doc:capabilities) |
| Stream work without blocking the interface | [Jobs and events](doc:jobs) |
| Choose engines and configure fallback | [Routing](doc:routing) |
| Run the same application on another machine | [Network modes](doc:network) |
| Connect an OpenAI-compatible chat endpoint | [Services](doc:services) |

## Module boundaries {#modules}

| CMake target | Purpose | CyEIP dependencies |
| --- | --- | --- |
| `CyEIP::Core` | Capabilities, runtime, jobs, resources, configuration | None |
| `CyEIP::Std` | Optional shared contracts, currently `llm.chat` | Core |
| `CyEIP::Net` | Protocol, WebSockets, TLS, relay and encryption | Core |
| `CyEIP::Peer` | Remote provider on the calling side | Net |
| `CyEIP::Host` | Expose registered local implementations | Net |
| `CyEIP::OpenAI` | OpenAI-compatible chat adapter | Std, Net |
| `CyEIP::Cli` | Shared flags, connection reports, host loop | Peer, Host |
| `CyEIP::CyEIP` | All enabled modules and their feature defines | Enabled modules |

Core contains no application-specific capability. CyEIP supplies no GUI and does not require a particular UI framework, GPU runtime or model. Your handlers own that work.

## Version and scope {#scope}

This manual describes CyEIP 0.1.0, in development. Windows and Linux are the established build targets in the project; a macOS preset exists but macOS remains unverified. Capability contracts, serialization and deployment settings belong to your application. See [troubleshooting and limits](doc:troubleshooting#limits) and the [MIT license](doc:license).
