#include <cyeip/Error.h>

namespace cyeip {

std::string_view toString(ErrorCode code) {
    switch (code) {
    case ErrorCode::unavailable: return "unavailable";
    case ErrorCode::notFound: return "notFound";
    case ErrorCode::versionMismatch: return "versionMismatch";
    case ErrorCode::unauthenticated: return "unauthenticated";
    case ErrorCode::permissionDenied: return "permissionDenied";
    case ErrorCode::invalidArgument: return "invalidArgument";
    case ErrorCode::resourceExhausted: return "resourceExhausted";
    case ErrorCode::timeout: return "timeout";
    case ErrorCode::cancelled: return "cancelled";
    case ErrorCode::connectionLost: return "connectionLost";
    case ErrorCode::providerError: return "providerError";
    case ErrorCode::internal: return "internal";
    }
    return "internal";
}

std::string Error::describe() const {
    std::string out(toString(code));
    if (!message.empty()) {
        out += ": ";
        out += message;
    }
    if (!provider.empty()) {
        out += " (";
        out += provider;
        out += ")";
    }
    return out;
}

bool allowsFallback(ErrorCode code) {
    switch (code) {
    case ErrorCode::unavailable:
    case ErrorCode::notFound:
    case ErrorCode::versionMismatch:
    case ErrorCode::unauthenticated:
    case ErrorCode::permissionDenied:
    case ErrorCode::resourceExhausted:
    case ErrorCode::connectionLost:
        return true;
    default:
        return false;
    }
}

} // namespace cyeip
