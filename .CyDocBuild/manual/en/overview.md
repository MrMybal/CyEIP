---
id: overview
title: CyEIP at a glance
description: Choose where an application's capabilities run without changing its calling code.
section: Start
order: 0
revision: 3
kind: guide
previous:
next: quickstart
---

## One application, several engines {#purpose}

CyEIP (Cy External Interface Protocol) is a C++20 library under the MIT license. An application declares typed capabilities and can execute them in its own process, on another instance of the same application, or through a service adapter. The caller keeps the same `Runtime::start<C>()` and `Job<C>` interface.

The local engine remains the default. A peer is your application running in host mode; it is not a server that accepts arbitrary code. An external service implements a known contract through an adapter. The optional OpenAI adapter supports the `llm.chat` contract from `Std`.

```diagram
{"type":"flow","title":"Choose an execution provider","nodes":[{"id":"app","label":"Application / Job<C>","x":0,"y":140,"width":230},{"id":"route","label":"Runtime routing","x":270,"y":140,"width":230},{"id":"local","label":"Local engine","x":550,"y":0,"width":230},{"id":"peer","label":"Same application: host","x":550,"y":140,"width":230},{"id":"service","label":"External service adapter","x":550,"y":280,"width":230}],"edges":[{"from":"app","to":"route"},{"from":"route","to":"local"},{"from":"route","to":"peer"},{"from":"route","to":"service"}],"description":"The caller starts one typed job. Routing chooses the engine that executes it."}
```

## Find your starting point {#start}

| Goal | Read |
| --- | --- |
| Build CyEIP and try the demonstration | [Quickstart](doc:quickstart) |
| Add the library to a CMake application | [Integration](doc:integration) |
| Adapt an existing AI or heavy compute engine | [Engine implementation guide](doc:engine-integration) |
| Define your own contracts | [Capabilities](doc:capabilities) |
| Stream work without blocking the interface | [Jobs and events](doc:jobs) |
| Choose engines and configure fallback | [Routing](doc:routing) |
| Run the same application on another machine | [Network modes](doc:network) |
| Connect an OpenAI-compatible chat endpoint | [Services](doc:services) |

Follow the main path with **Next**: build the demo, integrate one capability, then deploy it. Use the task links above to jump directly to an existing engine or a connection problem.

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

The arrows point from a module to its dependencies. Select a node for its role and topic link. **Explore graph** enables panning/zooming; **Text view: nodes and connections** gives the same relationships as a list. The umbrella target includes the enabled modules.

```graph
{"id":"module-map","title":"Module dependencies","controls":"minimal","nodes":[{"id":"core","title":"Core","description":"Typed jobs, resources and routing.","x":0,"y":140,"inputs":[{"id":"used","label":"Used by","type":"data"}],"outputs":[{"id":"needs","label":"Requires","type":"data"}],"link":"doc:api#runtime"},{"id":"std","title":"Std","description":"Shared optional contracts, including llm.chat.","x":320,"y":0,"inputs":[{"id":"used","label":"Used by","type":"data"}],"outputs":[{"id":"needs","label":"Requires","type":"data"}],"link":"doc:capabilities"},{"id":"net","title":"Net","description":"Transport, TLS and protocol.","x":320,"y":280,"inputs":[{"id":"used","label":"Used by","type":"data"}],"outputs":[{"id":"needs","label":"Requires","type":"data"}],"link":"doc:network"},{"id":"peer","title":"Peer","description":"Run jobs on another application instance.","x":640,"y":140,"inputs":[{"id":"used","label":"Used by","type":"data"}],"outputs":[{"id":"needs","label":"Requires","type":"data"}],"link":"doc:network"},{"id":"host","title":"Host","description":"Expose registered local handlers.","x":640,"y":420,"inputs":[{"id":"used","label":"Used by","type":"data"}],"outputs":[{"id":"needs","label":"Requires","type":"data"}],"link":"doc:network"},{"id":"openai","title":"OpenAI","description":"Connect an existing compatible chat API.","x":640,"y":0,"inputs":[{"id":"used","label":"Used by","type":"data"}],"outputs":[{"id":"needs","label":"Requires","type":"data"}],"link":"doc:services"},{"id":"cli","title":"Cli","description":"Configure clients and hosts from command-line options.","x":960,"y":280,"inputs":[{"id":"used","label":"Used by","type":"data"}],"outputs":[{"id":"needs","label":"Requires","type":"data"}],"link":"doc:cli"}],"links":[{"from":["std","needs"],"to":["core","used"]},{"from":["net","needs"],"to":["core","used"]},{"from":["peer","needs"],"to":["net","used"]},{"from":["host","needs"],"to":["net","used"]},{"from":["openai","needs"],"to":["std","used"]},{"from":["openai","needs"],"to":["net","used"]},{"from":["cli","needs"],"to":["peer","used"]},{"from":["cli","needs"],"to":["host","used"]}]}
```

## Version and scope {#scope}

This manual describes CyEIP 0.1.0, in development. Windows and Linux are the established build targets in the project; a macOS preset exists but macOS remains unverified. Capability contracts, serialization and deployment settings belong to your application. See [troubleshooting and limits](doc:troubleshooting#limits) and the [MIT license](doc:license).
