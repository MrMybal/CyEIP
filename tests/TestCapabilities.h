#pragma once

// Capabilities defined by the tests themselves, like an application would.

#include <cyeip/Capability.h>
#include <cyeip/Resource.h>

#include <string>
#include <string_view>
#include <vector>

namespace testcaps {

struct UpperRequest {
    std::string text;
};
struct UpperResult {
    std::string text;
};
struct Upper {
    static constexpr std::string_view name = "test.upper";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = UpperRequest;
    using Result = UpperResult;
};

struct CountRequest {
    int count = 3;
    int delayMs = 0;
    std::string prefix = "token";
};
struct CountChunk {
    std::string text;
    int index = 0;
};
struct CountResult {
    int emitted = 0;
};
struct Count {
    static constexpr std::string_view name = "test.count";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::serverStream;
    using Request = CountRequest;
    using Chunk = CountChunk;
    using Result = CountResult;
};

struct EchoRequest {
    std::string tag;
};
struct EchoInput {
    std::string text;
};
struct EchoChunk {
    std::string text;
};
struct EchoResult {
    int received = 0;
};
struct Echo {
    static constexpr std::string_view name = "test.echo";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::bidiStream;
    using Request = EchoRequest;
    using Input = EchoInput;
    using Chunk = EchoChunk;
    using Result = EchoResult;
};

struct FileRequest {
    cyeip::Resource input;
    std::string suffix;
};
struct FileResult {
    cyeip::Resource output;
    std::uint64_t inputSize = 0;
    std::string inputDigest;
};
// Appends a suffix to a file and returns the new file.
struct AppendFile {
    static constexpr std::string_view name = "test.append-file";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = FileRequest;
    using Result = FileResult;
};

struct SecretRequest {
    std::string path;
};
struct SecretResult {
    bool exists = false;
};
struct LocalSecret {
    static constexpr std::string_view name = "test.local-secret";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    static constexpr cyeip::Placement placement = cyeip::Placement::localOnly;
    using Request = SecretRequest;
    using Result = SecretResult;
};

struct SnapshotRequest {
    int count = 2;
};
struct SnapshotChunk {
    int index = 0;
    cyeip::Resource file; // produced while the job runs
};
struct SnapshotResult {
    int produced = 0;
};
// Streams files: each chunk carries a resource.
struct Snapshots {
    static constexpr std::string_view name = "test.snapshots";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::serverStream;
    using Request = SnapshotRequest;
    using Chunk = SnapshotChunk;
    using Result = SnapshotResult;
};

struct CollectRequest {};
struct CollectInput {
    cyeip::Resource file; // sent while the job runs
};
struct CollectChunk {
    std::string content;
};
struct CollectResult {
    int files = 0;
};
// Receives files as inputs and echoes their content.
struct Collect {
    static constexpr std::string_view name = "test.collect";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::bidiStream;
    using Request = CollectRequest;
    using Input = CollectInput;
    using Chunk = CollectChunk;
    using Result = CollectResult;
};

} // namespace testcaps
