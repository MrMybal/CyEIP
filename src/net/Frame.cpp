#include <cyeip/Net.h>

#include <cctype>
#include <charconv>

namespace cyeip::net {

const ModuleInfo &moduleInfo() {
    static const ModuleInfo info{"Net", "Frames, codec, protocol and WebSocket transport", "M2", true};
    return info;
}

std::string_view toString(MessageType type) {
    switch (type) {
    case MessageType::hello: return "HELLO";
    case MessageType::welcome: return "WELCOME";
    case MessageType::reject: return "REJECT";
    case MessageType::call: return "CALL";
    case MessageType::input: return "INPUT";
    case MessageType::inputEnd: return "INPUT_END";
    case MessageType::cancel: return "CANCEL";
    case MessageType::accepted: return "ACCEPTED";
    case MessageType::chunk: return "CHUNK";
    case MessageType::progress: return "PROGRESS";
    case MessageType::result: return "RESULT";
    case MessageType::error: return "ERROR";
    case MessageType::blobHave: return "BLOB_HAVE";
    case MessageType::blobHaveReply: return "BLOB_HAVE_REPLY";
    case MessageType::blobPut: return "BLOB_PUT";
    case MessageType::blobStored: return "BLOB_STORED";
    case MessageType::blobGet: return "BLOB_GET";
    case MessageType::blobData: return "BLOB_DATA";
    case MessageType::ping: return "PING";
    case MessageType::pong: return "PONG";
    case MessageType::ack: return "ACK";
    case MessageType::bye: return "BYE";
    case MessageType::relayHost: return "RELAY_HOST";
    case MessageType::relayReady: return "RELAY_READY";
    case MessageType::relayIncoming: return "RELAY_INCOMING";
    case MessageType::relayAccept: return "RELAY_ACCEPT";
    case MessageType::relayJoin: return "RELAY_JOIN";
    case MessageType::relayPaired: return "RELAY_PAIRED";
    case MessageType::relayError: return "RELAY_ERROR";
    case MessageType::secureInit: return "SECURE_INIT";
    case MessageType::secureAccept: return "SECURE_ACCEPT";
    }
    return "UNKNOWN";
}

namespace {

void putU32(Bytes &out, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        out[at + std::size_t(i)] = static_cast<char>((v >> (24 - 8 * i)) & 0xff);
}
void putU64(Bytes &out, std::size_t at, std::uint64_t v) {
    for (int i = 0; i < 8; ++i)
        out[at + std::size_t(i)] = static_cast<char>((v >> (56 - 8 * i)) & 0xff);
}
std::uint32_t getU32(std::span<const char> in, std::size_t at) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
        v = (v << 8) | static_cast<std::uint8_t>(in[at + std::size_t(i)]);
    return v;
}
std::uint64_t getU64(std::span<const char> in, std::size_t at) {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v = (v << 8) | static_cast<std::uint8_t>(in[at + std::size_t(i)]);
    return v;
}

bool knownType(std::uint8_t t) {
    switch (static_cast<MessageType>(t)) {
    case MessageType::hello: case MessageType::welcome: case MessageType::reject: case MessageType::call:
    case MessageType::input: case MessageType::inputEnd: case MessageType::cancel: case MessageType::accepted:
    case MessageType::chunk: case MessageType::progress: case MessageType::result: case MessageType::error:
    case MessageType::blobHave: case MessageType::blobHaveReply: case MessageType::blobPut:
    case MessageType::blobStored: case MessageType::blobGet: case MessageType::blobData: case MessageType::ping:
    case MessageType::pong: case MessageType::bye: case MessageType::relayHost: case MessageType::relayReady:
    case MessageType::relayIncoming: case MessageType::relayAccept: case MessageType::relayJoin:
    case MessageType::relayPaired: case MessageType::relayError: case MessageType::ack:
    case MessageType::secureInit: case MessageType::secureAccept:
        return true;
    }
    return false;
}

} // namespace

Bytes encodeFrame(const Frame &frame) {
    Bytes out(frameHeaderSize + frame.meta.size() + frame.payload.size());
    out[0] = static_cast<char>(frame.type);
    out[1] = static_cast<char>(frame.flags);
    out[2] = 0;
    out[3] = 0;
    putU64(out, 4, frame.job);
    putU32(out, 12, static_cast<std::uint32_t>(frame.meta.size()));
    std::copy(frame.meta.begin(), frame.meta.end(), out.begin() + frameHeaderSize);
    std::copy(frame.payload.begin(), frame.payload.end(),
              out.begin() + static_cast<std::ptrdiff_t>(frameHeaderSize + frame.meta.size()));
    return out;
}

Result<Frame> decodeFrame(std::span<const char> message, std::size_t maxBytes) {
    if (message.size() < frameHeaderSize)
        return Error{ErrorCode::invalidArgument, "frame shorter than its header"};
    if (message.size() > maxBytes + frameHeaderSize)
        return Error{ErrorCode::resourceExhausted, "frame larger than the limit"};
    const auto type = static_cast<std::uint8_t>(message[0]);
    if (!knownType(type))
        return Error{ErrorCode::invalidArgument, "unknown message type " + std::to_string(type)};
    const std::uint32_t metaSize = getU32(message, 12);
    if (metaSize > message.size() - frameHeaderSize)
        return Error{ErrorCode::invalidArgument, "metadata size exceeds the frame"};
    Frame f;
    f.type = static_cast<MessageType>(type);
    f.flags = static_cast<std::uint8_t>(message[1]);
    f.job = getU64(message, 4);
    f.meta.assign(message.begin() + frameHeaderSize, message.begin() + static_cast<std::ptrdiff_t>(frameHeaderSize + metaSize));
    f.payload.assign(message.begin() + static_cast<std::ptrdiff_t>(frameHeaderSize + metaSize), message.end());
    return f;
}

ErrorCode errorCodeFromString(std::string_view code) {
    for (int i = 0; i <= static_cast<int>(ErrorCode::internal); ++i) {
        const auto c = static_cast<ErrorCode>(i);
        if (cyeip::toString(c) == code)
            return c;
    }
    return ErrorCode::internal;
}

Error toError(const ErrorMeta &meta) {
    return Error{errorCodeFromString(meta.code), meta.message};
}

ErrorMeta toMeta(const Error &error) {
    return ErrorMeta{std::string(cyeip::toString(error.code)), error.message};
}

// ---------------------------------------------------------------------------------------
// URLs
// ---------------------------------------------------------------------------------------

std::string Url::text() const {
    std::string h = host.find(':') != std::string::npos ? "[" + host + "]" : host;
    return std::string(secure ? "wss://" : "ws://") + h + ":" + std::to_string(port) + path;
}

Result<std::pair<std::string, std::uint16_t>> parseHostPort(std::string_view text, std::uint16_t defaultPort) {
    std::string host;
    std::string_view portText;
    if (!text.empty() && text.front() == '[') {
        const auto close = text.find(']');
        if (close == std::string_view::npos)
            return Error{ErrorCode::invalidArgument, "unterminated IPv6 address in '" + std::string(text) + "'"};
        host = std::string(text.substr(1, close - 1));
        auto rest = text.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':')
                return Error{ErrorCode::invalidArgument, "invalid address '" + std::string(text) + "'"};
            portText = rest.substr(1);
        }
    } else {
        const auto colon = text.rfind(':');
        if (colon != std::string_view::npos && text.find(':') == colon) {
            host = std::string(text.substr(0, colon));
            portText = text.substr(colon + 1);
        } else {
            host = std::string(text);
        }
    }
    std::uint16_t port = defaultPort;
    if (!portText.empty()) {
        unsigned value = 0;
        auto [ptr, ec] = std::from_chars(portText.data(), portText.data() + portText.size(), value);
        if (ec != std::errc{} || ptr != portText.data() + portText.size() || value > 65535)
            return Error{ErrorCode::invalidArgument, "invalid port in '" + std::string(text) + "'"};
        port = static_cast<std::uint16_t>(value);
    }
    if (host.empty())
        host = "0.0.0.0";
    return std::pair{host, port};
}

Result<Url> parseUrl(std::string_view text) {
    Url url;
    auto starts = [&](std::string_view p) {
        if (text.size() >= p.size()) {
            for (std::size_t i = 0; i < p.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(text[i])) != p[i])
                    return false;
            return true;
        }
        return false;
    };
    std::string_view rest;
    if (starts("wss://")) {
        rest = text.substr(6);
    } else if (starts("https://")) {
        rest = text.substr(8);
    } else if (starts("ws://")) {
        url.secure = false;
        rest = text.substr(5);
    } else if (starts("http://")) {
        url.secure = false;
        rest = text.substr(7);
    } else {
        return Error{ErrorCode::invalidArgument, "URL must start with ws://, wss://, http:// or https://: '" +
                                                     std::string(text) + "'"};
    }
    const auto slash = rest.find('/');
    const auto authority = rest.substr(0, slash);
    if (slash != std::string_view::npos)
        url.path = std::string(rest.substr(slash));
    if (authority.find('@') != std::string_view::npos)
        return Error{ErrorCode::invalidArgument, "credentials in URLs are not allowed; use a token"};
    auto hp = parseHostPort(authority, url.secure ? 443 : 80);
    if (!hp)
        return hp.error();
    url.host = hp->first;
    url.port = hp->second;
    if (authority.empty() || url.host == "0.0.0.0")
        return Error{ErrorCode::invalidArgument, "URL without a host: '" + std::string(text) + "'"};
    return url;
}

bool isLoopback(std::string_view host) {
    return host == "127.0.0.1" || host == "::1" || host == "localhost" || host.rfind("127.", 0) == 0;
}

} // namespace cyeip::net
