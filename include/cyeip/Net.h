#pragma once

// CyEIP::Net: frames, message metadata, URLs, TLS settings and WebSocket
// connections (docs/DESIGN.md, section 10). Boost and OpenSSL stay behind this
// header: applications never include them.

#include <cyeip/Codec.h>
#include <cyeip/Connection.h>
#include <cyeip/Core.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cyeip::net {

CYEIP_API const ModuleInfo &moduleInfo();

// ---------------------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------------------

enum class MessageType : std::uint8_t {
    hello = 1,
    welcome = 2,
    reject = 3,
    call = 10,
    input = 11,
    inputEnd = 12,
    cancel = 13,
    accepted = 20,
    chunk = 21,
    progress = 22,
    result = 23,
    error = 24,
    blobHave = 30,
    blobHaveReply = 31,
    blobPut = 32,
    blobStored = 33,
    blobGet = 34,
    blobData = 35,
    ping = 40,
    pong = 41,
    ack = 42,
    bye = 50,
    relayHost = 60,
    relayReady = 61,
    relayIncoming = 62,
    relayAccept = 63,
    relayJoin = 64,
    relayPaired = 65,
    relayError = 66,
    secureInit = 70,
    secureAccept = 71,
};

CYEIP_API std::string_view toString(MessageType type);

constexpr std::size_t frameHeaderSize = 16;
constexpr std::size_t defaultMaxFrameBytes = 16u * 1024u * 1024u;
constexpr std::size_t blobChunkBytes = 256u * 1024u;

struct Frame {
    MessageType type = MessageType::bye;
    std::uint8_t flags = 0;
    std::uint64_t job = 0; // 0 = the connection itself
    Bytes meta;            // msgpack structure of the type
    Bytes payload;         // raw bytes (encoded application value or resource chunk)
};

CYEIP_API Bytes encodeFrame(const Frame &frame);
CYEIP_API Result<Frame> decodeFrame(std::span<const char> message, std::size_t maxBytes = defaultMaxFrameBytes);

template <class Meta> Frame makeFrame(MessageType type, std::uint64_t job, const Meta &meta, Bytes payload = {}) {
    Frame f;
    f.type = type;
    f.job = job;
    auto encoded = encode(meta);
    if (encoded)
        f.meta = std::move(encoded).value();
    f.payload = std::move(payload);
    return f;
}

template <class Meta> Result<Meta> readMeta(const Frame &frame) {
    if (frame.meta.empty())
        return Meta{};
    return decode<Meta>(frame.meta);
}

// ---------------------------------------------------------------------------------------
// Message metadata (docs/DESIGN.md, section 10.3)
// ---------------------------------------------------------------------------------------

constexpr std::uint32_t protocolVersion = 1;

struct ByeMeta {
    std::string reason;
};

// Number of replayable frames received so far (docs/DESIGN.md, section 10.6).
struct AckMeta {
    std::uint64_t received = 0;
};

// Resuming a session after a reconnection.
struct ResumeMeta {
    std::string session;
    std::string key;
    std::uint64_t received = 0; // replayable frames received from the host
};

struct HelloMeta {
    std::vector<std::uint32_t> protocol{protocolVersion};
    std::string app;
    std::string appVersion;
    std::string token;
    std::vector<std::string> features;
    std::optional<ResumeMeta> resume;
};

struct LimitsMeta {
    std::uint64_t maxFrameBytes = defaultMaxFrameBytes;
    std::uint32_t maxJobs = 16;
    std::uint64_t maxResourceBytes = 4ull * 1024 * 1024 * 1024;
};

struct WelcomeMeta {
    std::uint32_t protocol = protocolVersion;
    std::string session;          // identifies the session for a later resume
    std::string resumeKey;        // secret needed to resume it
    std::uint32_t resumeGraceMs = 0; // how long the host keeps the session after a disconnection
    bool resumed = false;         // this connection continues an earlier session
    std::uint64_t received = 0;   // replayable frames received from the client (resume)
    std::string app;
    std::string appVersion;
    std::vector<RemoteCapability> capabilities;
    MachineInfo machine;
    LimitsMeta limits;
};

struct ErrorMeta {
    std::string code; // toString(ErrorCode)
    std::string message;
};

struct CallMeta {
    std::string capability;
    std::uint16_t major = 1;
    std::uint16_t minor = 0;
    std::vector<std::string> resources; // digests that must be in the host cache
};

struct AcceptedMeta {
    std::uint32_t queuePosition = 0;
};

struct ProgressMeta {
    float fraction = -1.0f;
    std::string stage;
    std::string message;
};

struct ChunkMeta {
    std::vector<ResourceRef> resources; // produced resources referenced by this chunk
};

struct ResultMeta {
    std::vector<ResourceRef> resources; // produced resources, fetched with BLOB_GET
};

struct BlobListMeta {
    std::vector<std::string> digests;
};

struct BlobChunkMeta {
    std::string digest;
    std::uint64_t offset = 0;
    std::uint64_t total = 0;
};

struct BlobStoredMeta {
    std::string digest;
    bool ok = true;
    std::string message;
};

struct BlobGetMeta {
    std::string digest;
};

struct PingMeta {
    std::int64_t time = 0; // sender clock, microseconds
};

struct RelayHostMeta {
    std::string room;
    std::string key;
};
struct RelayIncomingMeta {
    std::string session;
};
struct RelayAcceptMeta {
    std::string room;
    std::string session;
    std::string key;
};
struct RelayJoinMeta {
    std::string room;
};

CYEIP_API Error toError(const ErrorMeta &meta);
CYEIP_API ErrorMeta toMeta(const Error &error);
CYEIP_API ErrorCode errorCodeFromString(std::string_view code);

// ---------------------------------------------------------------------------------------
// URLs and TLS
// ---------------------------------------------------------------------------------------

struct Url {
    bool secure = true; // wss
    std::string host;
    std::uint16_t port = 0;
    std::string path = "/";
    std::string text() const;
};

// Accepts ws://, wss://, http:// and https:// (the latter two map to ws/wss).
CYEIP_API Result<Url> parseUrl(std::string_view text);
// "host:port", "[::1]:port" or ":port".
CYEIP_API Result<std::pair<std::string, std::uint16_t>> parseHostPort(std::string_view text, std::uint16_t defaultPort);
CYEIP_API bool isLoopback(std::string_view host);

struct ClientTls {
    std::string fingerprint;        // "sha256:..." pins the server certificate (self-signed hosts)
    std::string caFile;             // extra trusted CA bundle (PEM)
    bool insecureSkipVerify = false; // tests only: accept any certificate
};

struct ServerTls {
    bool enabled = true;
    std::string certFile; // PEM; empty = self-signed certificate in certDirectory
    std::string keyFile;
    std::string certDirectory;  // where the self-signed certificate is kept (stable fingerprint)
    std::string commonName = "cyeip";
};

// Self-signed certificate for a host or a relay, created once and reused.
struct CertificateFiles {
    std::string certFile;
    std::string keyFile;
    std::string fingerprint; // "sha256:AB:CD:..."
};
CYEIP_API Result<CertificateFiles> ensureSelfSignedCertificate(const std::string &directory,
                                                               const std::string &commonName);
// Per-user, per-application directory that keeps self-signed certificates across runs, so
// that their fingerprint stays the same: %APPDATA%, ~/Library/Application Support or
// $XDG_CONFIG_HOME (~/.config), then cyeip/<appId>.
CYEIP_API std::string defaultCertificateDirectory(const std::string &appId);
CYEIP_API Result<std::string> certificateFingerprint(const std::string &certFile);
// Normalizes "sha256:ab:cd..." / "AB CD ..." / hex to "sha256:AB:CD:..." for comparison.
CYEIP_API std::string normalizeFingerprint(std::string_view text);

// Random URL-safe secret for tokens and relay rooms (at least 128 bits).
CYEIP_API std::string randomSecret(std::size_t bytes = 24);
// Comparison that does not leak the position of the first difference.
CYEIP_API bool constantTimeEquals(std::string_view a, std::string_view b);

// ---------------------------------------------------------------------------------------
// Connections
// ---------------------------------------------------------------------------------------

enum class Priority : std::uint8_t { control = 0, job = 1, bulk = 2 };

// Runs the network event loop on its own thread.
class CYEIP_API IoThread {
public:
    IoThread();
    ~IoThread();
    IoThread(const IoThread &) = delete;
    IoThread &operator=(const IoThread &) = delete;
    void post(std::function<void()> fn);
    // Runs fn after delay on the network thread; the returned handle cancels it when destroyed.
    std::shared_ptr<void> schedule(std::chrono::milliseconds delay, std::function<void()> fn);
    void *nativeContext(); // boost::asio::io_context*, for the implementation
    void stop();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_; // shared with the network thread, which may outlive this object
};

// A WebSocket carrying binary messages, plain or TLS, whichever side dialed.
class Connection {
public:
    using MessageHandler = std::function<void(Bytes &&)>;
    using CloseHandler = std::function<void(const Error &)>;

    virtual ~Connection() = default;
    // Starts reading. Handlers run on the network thread. Calling start() again replaces the handlers.
    virtual void start(MessageHandler onMessage, CloseHandler onClose) = 0;
    // Thread-safe. onWritten runs on the network thread once the message is on the wire.
    virtual void send(Bytes message, Priority priority = Priority::job, std::function<void()> onWritten = {}) = 0;
    virtual void close(const std::string &reason = {}) = 0;
    virtual bool isOpen() const = 0;
    virtual std::string remoteAddress() const = 0;
    virtual bool secure() const = 0;
    virtual std::string peerFingerprint() const = 0; // TLS only
    void sendFrame(const Frame &frame, Priority priority = Priority::job, std::function<void()> onWritten = {}) {
        send(encodeFrame(frame), priority, std::move(onWritten));
    }
};

using ConnectHandler = std::function<void(Result<std::shared_ptr<Connection>>)>;

struct ConnectOptions {
    ClientTls tls;
    std::chrono::milliseconds timeout{15000};
    std::size_t maxMessageBytes = defaultMaxFrameBytes + frameHeaderSize;
};

CYEIP_API void connect(IoThread &io, const Url &url, const ConnectOptions &options, ConnectHandler done);

class CYEIP_API Listener {
public:
    using AcceptHandler = std::function<void(std::shared_ptr<Connection>)>;
    virtual ~Listener() = default;
    virtual std::uint16_t port() const = 0;
    virtual std::string address() const = 0;
    virtual bool secure() const = 0;
    virtual void close() = 0;

    static Result<std::shared_ptr<Listener>> listen(IoThread &io, const std::string &host, std::uint16_t port,
                                                    const ServerTls &tls, AcceptHandler onAccept,
                                                    std::size_t maxMessageBytes = defaultMaxFrameBytes +
                                                                                  frameHeaderSize);
};

// ---------------------------------------------------------------------------------------
// Relay (docs/DESIGN.md, section 11.3)
// ---------------------------------------------------------------------------------------

// Client side: connects to a relay, joins a room and returns a connection paired with the host.
CYEIP_API void joinRelay(IoThread &io, const Url &relay, const std::string &room, const ConnectOptions &options,
                         ConnectHandler done, std::chrono::milliseconds pairTimeout = std::chrono::seconds(30));

// Host side: keeps a control connection to a relay and opens one data connection per client.
class CYEIP_API RelayRegistration {
public:
    using ClientHandler = std::function<void(std::shared_ptr<Connection>)>;
    using StateHandler = std::function<void(ConnectionState, std::optional<Error>)>;
    virtual ~RelayRegistration() = default;
    virtual void stop() = 0;
    static std::shared_ptr<RelayRegistration> start(IoThread &io, const Url &relay, const std::string &room,
                                                    const std::string &key, const ConnectOptions &options,
                                                    ClientHandler onClient, StateHandler onState);
};

struct RelayServerOptions {
    std::string listen = "0.0.0.0:8443";
    ServerTls tls;
    std::string key;                 // required from hosts when not empty
    std::uint32_t maxRooms = 256;
    std::uint32_t maxSessionsPerRoom = 16;
    std::uint32_t pairTimeoutMs = 30000;
    std::size_t maxMessageBytes = defaultMaxFrameBytes + frameHeaderSize;
};

// The relay itself (used by cyeip-relay and by tests).
class CYEIP_API RelayServer {
public:
    using Log = std::function<void(const std::string &)>;
    virtual ~RelayServer() = default;
    virtual std::uint16_t port() const = 0;
    virtual std::string address() const = 0;
    virtual std::size_t rooms() const = 0;
    virtual std::size_t sessions() const = 0;
    virtual void stop() = 0;
    static Result<std::shared_ptr<RelayServer>> start(IoThread &io, const RelayServerOptions &options, Log log = {});
};

// ---------------------------------------------------------------------------------------
// End-to-end encryption (docs/DESIGN.md, section 11.4)
// ---------------------------------------------------------------------------------------

// Wraps a connection that crosses an untrusted relay. Both sides prove they know
// the access token (which the relay never sees); the keys also come from an
// ephemeral X25519 exchange, so recorded traffic stays private if the token leaks
// later. Every message is then sealed with AES-256-GCM.
CYEIP_API void secureClient(IoThread &io, std::shared_ptr<Connection> inner, const std::string &token,
                            ConnectHandler done, std::chrono::milliseconds timeout = std::chrono::seconds(15));
CYEIP_API void secureServer(IoThread &io, std::shared_ptr<Connection> inner, const std::string &token,
                            ConnectHandler done, std::chrono::milliseconds timeout = std::chrono::seconds(15));

} // namespace cyeip::net
