#pragma once

// A file or binary block used as a job input or output (docs/DESIGN.md, section 8).
// Locally, a Resource is passed as is (path or memory, no copy). Over the network,
// it travels by content digest: the host keeps it in its cache and the client
// gets produced resources back.

#include <cyeip/Error.h>
#include <cyeip/Export.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cyeip {

// What a Resource looks like on the wire.
struct ResourceRef {
    std::string digest; // "sha256:<64 hex>"
    std::uint64_t size = 0;
    std::string mime;
    std::string name;
};

class CYEIP_API Resource {
public:
    Resource(); // empty

    // A file that stays where it is. Fails if it cannot be read.
    static Result<Resource> fromFile(const std::filesystem::path &path, std::string mime = {});
    // A block held in memory.
    static Resource fromBytes(std::vector<char> bytes, std::string mime = {}, std::string name = {});
    // A reference whose content is not available here (used by the network layer).
    static Resource fromRef(const ResourceRef &ref, std::filesystem::path localPath = {});

    bool empty() const;
    bool inMemory() const;
    bool available() const; // content readable here (memory or existing file)

    const std::filesystem::path &localPath() const; // empty for an in-memory resource
    std::span<const char> bytes() const;            // empty for a file resource
    std::uint64_t size() const;
    const std::string &mime() const;
    const std::string &name() const;

    // "sha256:<hex>", computed once and cached (thread-safe).
    const std::string &digest() const;
    ResourceRef ref() const;

    Result<std::vector<char>> readAll() const;
    // Reads [offset, offset + size) into out; returns the number of bytes read.
    Result<std::size_t> read(std::uint64_t offset, std::span<char> out) const;
    // Writes the content to path (creating parent directories).
    Result<void> saveTo(const std::filesystem::path &path) const;

    friend bool operator==(const Resource &a, const Resource &b);

private:
    struct State;
    explicit Resource(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

// SHA-256 of a block, as "sha256:<hex>".
CYEIP_API std::string sha256Digest(std::span<const char> data);
CYEIP_API Result<std::string> sha256DigestOfFile(const std::filesystem::path &path);

namespace detail {

// Installed by the network layer while it encodes or decodes a message, so that
// Resource fields are collected (encode) or resolved against the cache (decode).
class ResourceCodecContext {
public:
    virtual ~ResourceCodecContext() = default;
    virtual ResourceRef onEncode(const Resource &resource) = 0;
    virtual Resource onDecode(const ResourceRef &ref) = 0;
};

CYEIP_API ResourceCodecContext *currentResourceContext();

class CYEIP_API ScopedResourceContext {
public:
    explicit ScopedResourceContext(ResourceCodecContext *context);
    ~ScopedResourceContext();
    ScopedResourceContext(const ScopedResourceContext &) = delete;
    ScopedResourceContext &operator=(const ScopedResourceContext &) = delete;

private:
    ResourceCodecContext *previous_;
};

} // namespace detail
} // namespace cyeip
