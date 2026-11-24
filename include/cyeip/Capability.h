#pragma once

// Capability declaration (docs/DESIGN.md, section 4). A capability is a traits type:
//
//   struct Separate {
//       static constexpr std::string_view name    = "monapp.separate";
//       static constexpr cyeip::Version   version = {1, 0};
//       static constexpr cyeip::Shape     shape   = cyeip::Shape::unary;
//       using Request = SeparateRequest;
//       using Result  = SeparateResult;
//       // optional: using Chunk = ...; using Input = ...;
//       // optional: static constexpr cyeip::Placement placement = cyeip::Placement::any;
//       // optional: static constexpr bool idempotent = false;
//   };
//
// Request, Result, Chunk and Input are aggregate structs: reflect-cpp serializes them
// by field name for the network, with no macro.

#include <cstdint>
#include <string_view>
#include <type_traits>

namespace cyeip {

enum class Shape : std::uint8_t {
    unary,        // 1 request -> 1 result
    serverStream, // 1 request -> N chunks + 1 result
    clientStream, // request + N inputs -> 1 result
    bidiStream,   // request + N inputs -> N chunks + 1 result
};

enum class Placement : std::uint8_t {
    localOnly,  // never exposed by a host nor sent to a remote provider
    any,        // local, peer or service, chosen by the configuration (default)
    remoteOnly, // requires a peer or service provider
};

// Version of a capability contract: same major = compatible.
struct Version {
    std::uint16_t major = 1;
    std::uint16_t minor = 0;
    friend constexpr bool operator==(Version, Version) = default;
};

constexpr bool hasChunks(Shape s) {
    return s == Shape::serverStream || s == Shape::bidiStream;
}
constexpr bool hasInputs(Shape s) {
    return s == Shape::clientStream || s == Shape::bidiStream;
}

// Placeholder used when a shape has no chunks or no inputs.
struct Nothing {
    friend constexpr bool operator==(Nothing, Nothing) = default;
};

namespace detail {
template <class C>
concept DeclaresChunk = requires { typename C::Chunk; };
template <class C>
concept DeclaresInput = requires { typename C::Input; };
template <class C>
concept DeclaresPlacement = requires {
    { C::placement } -> std::convertible_to<Placement>;
};
template <class C>
concept DeclaresIdempotent = requires {
    { C::idempotent } -> std::convertible_to<bool>;
};

template <class C> struct ChunkOf {
    using type = Nothing;
};
template <DeclaresChunk C> struct ChunkOf<C> {
    using type = typename C::Chunk;
};
template <class C> struct InputOf {
    using type = Nothing;
};
template <DeclaresInput C> struct InputOf<C> {
    using type = typename C::Input;
};
} // namespace detail

template <class C>
concept CapabilityTraits = requires {
    { C::name } -> std::convertible_to<std::string_view>;
    { C::version } -> std::convertible_to<Version>;
    { C::shape } -> std::convertible_to<Shape>;
    typename C::Request;
    typename C::Result;
} && (hasChunks(C::shape) == detail::DeclaresChunk<C>) && (hasInputs(C::shape) == detail::DeclaresInput<C>);

template <CapabilityTraits C> using ChunkOf = typename detail::ChunkOf<C>::type;
template <CapabilityTraits C> using InputOf = typename detail::InputOf<C>::type;

template <CapabilityTraits C> constexpr Placement placementOf() {
    if constexpr (detail::DeclaresPlacement<C>)
        return C::placement;
    else
        return Placement::any;
}

template <CapabilityTraits C> constexpr bool idempotentOf() {
    if constexpr (detail::DeclaresIdempotent<C>)
        return C::idempotent;
    else
        return false;
}

} // namespace cyeip
