#pragma once

// Normalized errors shared by every provider (docs/DESIGN.md, section 10.7) and a
// small Result<T> type: CyEIP reports expected failures as values, not exceptions.

#include <cyeip/Export.h>

#include <cassert>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace cyeip {

enum class ErrorCode {
    unavailable,       // no provider can run the job now (host unreachable, not connected)
    notFound,          // unknown capability
    versionMismatch,   // incompatible capability or protocol version
    unauthenticated,   // missing or wrong access token
    permissionDenied,  // capability not exposed, other application, refused by policy
    invalidArgument,   // request rejected or undecodable
    resourceExhausted, // queue full, size or quota exceeded
    timeout,           // deadline exceeded
    cancelled,         // cancelled by the application
    connectionLost,    // connection closed while the job was running
    providerError,     // the engine or the service failed (original message kept)
    internal,          // bug or unexpected state inside CyEIP
};

CYEIP_API std::string_view toString(ErrorCode code);

struct Error {
    ErrorCode code = ErrorCode::internal;
    std::string message;
    std::string provider; // label of the provider that produced the error, if any

    Error() = default;
    Error(ErrorCode c, std::string msg, std::string prov = {})
        : code(c), message(std::move(msg)), provider(std::move(prov)) {}

    // "unavailable: host is not connected (peer:colab-1)"
    CYEIP_API std::string describe() const;
};

// True when the router may try the next provider after this error (docs/DESIGN.md, section 6.2).
CYEIP_API bool allowsFallback(ErrorCode code);

template <class T> class [[nodiscard]] Result {
public:
    Result(T value) : data_(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : data_(std::in_place_index<1>, std::move(error)) {}

    bool ok() const noexcept { return data_.index() == 0; }
    explicit operator bool() const noexcept { return ok(); }

    T &value() & {
        assert(ok());
        return std::get<0>(data_);
    }
    const T &value() const & {
        assert(ok());
        return std::get<0>(data_);
    }
    T &&value() && {
        assert(ok());
        return std::get<0>(std::move(data_));
    }
    T *operator->() { return &value(); }
    const T *operator->() const { return &value(); }
    T &operator*() & { return value(); }
    const T &operator*() const & { return value(); }

    const Error &error() const {
        assert(!ok());
        return std::get<1>(data_);
    }

private:
    std::variant<T, Error> data_;
};

template <> class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(Error error) : error_(std::move(error)) {}

    bool ok() const noexcept { return !error_.has_value(); }
    explicit operator bool() const noexcept { return ok(); }
    const Error &error() const {
        assert(!ok());
        return *error_;
    }

private:
    std::optional<Error> error_;
};

} // namespace cyeip
