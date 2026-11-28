---
id: resources
title: Transfer files and binary data
description: Use Resource fields for uploads, cached inputs and downloaded job outputs.
section: Development
order: 5
revision: 2
parent: capabilities
kind: guide
previous: jobs
next: routing
---

## Put resources in typed payloads {#inputs}

`Resource` represents an existing file, memory bytes or a content reference. Include it directly in request, chunk or result aggregates so the selected provider can handle transfer. Locally, file resources retain their paths and memory resources share their data. Over a peer connection, resources travel by SHA-256 digest and content metadata rather than by a caller-controlled destination path.

```cpp
auto input = cyeip::Resource::fromFile("input.txt", "text/plain");
if (!input) { /* report input.error() */ }
else {
    auto job = runtime.start<MyFileCapability>({*input});
    // Keep the input file available until the job has consumed it.
}
```

`fromFile()` can fail. `fromBytes(bytes, mime, name)` constructs a memory resource. `fromRef()` does not fetch content by itself; `available()` tells you whether the data is readable at this location. `localPath()` is empty for memory resources.

## Produce an output {#outputs}

In a handler, create a file under `out.outputPath("report.txt")`, close or flush the writer, then call `Resource::fromFile()` and return that resource in your result. Use application-controlled filenames rather than untrusted request paths. The peer layer downloads produced resources before delivering their owning result or chunk.

```cpp
auto path = out.outputPath("report.txt");
{ std::ofstream stream(path); stream << "Completed\n"; }
auto report = cyeip::Resource::fromFile(path, "text/plain");
if (!report) return report.error();
return MyFileResult{*report};
```

This fragment assumes `<fstream>` and an enclosing handler returning `cyeip::Result<MyFileResult>`. `MyFileResult` must contain a `Resource` field. `examples/demo/main.cpp` provides the complete `wordcount` implementation.

## Read or retain the data {#retention}

`readAll()` loads the whole resource; check its result and avoid it for files too large to hold in memory. `read(offset, span)` supports bounded reads. `saveTo(path)` creates parent directories and copies the content to an application-owned destination. Use it to preserve outputs beyond temporary job directories or cache lifetimes.

`RuntimeOptions::workDirectory` selects the work root; its default is in the system temporary area. Decide storage retention and cleanup in your application rather than relying on a temporary cache as durable storage.

## Host limits {#limits}

The default host limit for one uploaded resource is 4 GiB; the cache limit is 16 GiB, with oldest files evicted. `HostOptions::limits` also limits clients, jobs and frames. These are configurable operational limits, not a guarantee that the machine has enough memory or disk space for every permitted workload.
