#pragma once

// Serialization of capability types (msgpack by field name, through reflect-cpp)
// and the type-erased description of a capability used by the runtime and the
// network layer.

#include <cyeip/Capability.h>
#include <cyeip/Error.h>
#include <cyeip/Resource.h>

#include <rfl.hpp>
#include <rfl/msgpack.hpp>

#include <msgpack.h>

#include <any>
#include <span>
#include <string>
#include <typeindex>
#include <vector>

namespace rfl {
template <> struct Reflector<cyeip::Resource> {
    using ReflType = cyeip::ResourceRef;
    static cyeip::Resource to(const ReflType &ref) noexcept {
        if (auto *context = cyeip::detail::currentResourceContext())
            return context->onDecode(ref);
        return cyeip::Resource::fromRef(ref);
    }
    static ReflType from(const cyeip::Resource &resource) {
        if (auto *context = cyeip::detail::currentResourceContext())
            return context->onEncode(resource);
        return resource.ref();
    }
};
} // namespace rfl

namespace cyeip {

using Bytes = std::vector<char>;

namespace detail {
// True when data is exactly one well-formed msgpack object whose announced lengths
// fit in data, nested at most maxDepth deep with at most maxElements elements in all.
// Checked before decoding: msgpack-c trusts the counts it reads (docs/DESIGN.md, section 12).
CYEIP_API bool validMsgpack(std::span<const char> data, std::size_t maxElements = 4'000'000,
                            std::size_t maxDepth = 32);
} // namespace detail

template <class T> Result<Bytes> encode(const T &value) {
    try {
        return rfl::msgpack::write(value);
    } catch (const std::exception &e) {
        return Error{ErrorCode::invalidArgument, std::string("encode failed: ") + e.what()};
    }
}

// Unknown fields are ignored and missing fields take their default value
// (docs/DESIGN.md, section 4.4). Malformed input is rejected before reflection.
template <class T> Result<T> decode(std::span<const char> bytes) {
    if (!detail::validMsgpack(bytes))
        return Error{ErrorCode::invalidArgument, "decode failed: malformed or oversized msgpack"};
    struct Zone {
        msgpack_zone zone;
        Zone() { msgpack_zone_init(&zone, 2048); }
        ~Zone() { msgpack_zone_destroy(&zone); }
    } zone;
    msgpack_object object;
    std::size_t offset = 0;
    const auto rc = msgpack_unpack(bytes.data(), bytes.size(), &offset, &zone.zone, &object);
    if (rc != MSGPACK_UNPACK_SUCCESS)
        return Error{ErrorCode::invalidArgument, "decode failed: malformed msgpack"};
    try {
        auto result = rfl::msgpack::read<T, rfl::DefaultIfMissing>(object);
        if (!result)
            return Error{ErrorCode::invalidArgument, std::string("decode failed: ") + result.error().what()};
        return std::move(*result);
    } catch (const std::exception &e) {
        return Error{ErrorCode::invalidArgument, std::string("decode failed: ") + e.what()};
    }
}

// Type-erased description of a capability: metadata plus codecs for its four types.
struct CapabilityBinding {
    std::string name;
    Version version;
    Shape shape = Shape::unary;
    Placement placement = Placement::any;
    bool idempotent = false;
    std::type_index type = typeid(void); // the traits type

    Result<Bytes> (*encodeRequest)(const std::any &) = nullptr;
    Result<std::any> (*decodeRequest)(std::span<const char>) = nullptr;
    Result<Bytes> (*encodeChunk)(const std::any &) = nullptr;
    Result<std::any> (*decodeChunk)(std::span<const char>) = nullptr;
    Result<Bytes> (*encodeInput)(const std::any &) = nullptr;
    Result<std::any> (*decodeInput)(std::span<const char>) = nullptr;
    Result<Bytes> (*encodeResult)(const std::any &) = nullptr;
    Result<std::any> (*decodeResult)(std::span<const char>) = nullptr;
};

namespace detail {
template <class T> Result<Bytes> encodeAny(const std::any &value) {
    const T *typed = std::any_cast<T>(&value);
    if (!typed)
        return Error{ErrorCode::internal, "encode: unexpected value type"};
    return encode(*typed);
}
template <class T> Result<std::any> decodeAny(std::span<const char> bytes) {
    auto decoded = decode<T>(bytes);
    if (!decoded)
        return decoded.error();
    return std::any(std::move(decoded).value());
}
} // namespace detail

// One binding per capability type, created on first use.
template <CapabilityTraits C> const CapabilityBinding &bindingOf() {
    static const CapabilityBinding binding = [] {
        CapabilityBinding b;
        b.name = std::string(C::name);
        b.version = C::version;
        b.shape = C::shape;
        b.placement = placementOf<C>();
        b.idempotent = idempotentOf<C>();
        b.type = typeid(C);
        b.encodeRequest = &detail::encodeAny<typename C::Request>;
        b.decodeRequest = &detail::decodeAny<typename C::Request>;
        b.encodeResult = &detail::encodeAny<typename C::Result>;
        b.decodeResult = &detail::decodeAny<typename C::Result>;
        if constexpr (hasChunks(C::shape)) {
            b.encodeChunk = &detail::encodeAny<ChunkOf<C>>;
            b.decodeChunk = &detail::decodeAny<ChunkOf<C>>;
        }
        if constexpr (hasInputs(C::shape)) {
            b.encodeInput = &detail::encodeAny<InputOf<C>>;
            b.decodeInput = &detail::decodeAny<InputOf<C>>;
        }
        return b;
    }();
    return binding;
}

} // namespace cyeip
