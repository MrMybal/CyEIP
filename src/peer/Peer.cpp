// The "peer:<name>" provider: client side of the CyEIP protocol.

#include <cyeip/Peer.h>

#include <condition_variable>
#include <chrono>
#include <deque>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace cyeip::peer {

const ModuleInfo &moduleInfo() {
    static const ModuleInfo info{"Peer", "Provider that runs jobs on a remote host", "M2", true};
    return info;
}

namespace {

std::int64_t nowMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string safeFileName(const ResourceRef &ref, std::size_t index) {
    std::string name;
    for (char c : ref.name)
        if (c != '/' && c != '\\' && c != ':' && c != '\0')
            name += c;
    if (name.empty() || name == "." || name == "..")
        name = ref.digest.size() > 15 ? ref.digest.substr(7, 8) : "resource";
    return std::to_string(index) + "-" + name;
}

// Collects the resources referenced by a request while it is encoded.
struct CollectResources final : detail::ResourceCodecContext {
    std::map<std::string, Resource> found;
    ResourceRef onEncode(const Resource &resource) override {
        auto ref = resource.ref();
        if (!ref.digest.empty() && resource.available())
            found[ref.digest] = resource;
        return ref;
    }
    Resource onDecode(const ResourceRef &ref) override { return Resource::fromRef(ref); }
};

// Resolves produced resources to the files downloaded for this job.
struct DownloadedResources final : detail::ResourceCodecContext {
    std::map<std::string, std::filesystem::path> files;
    ResourceRef onEncode(const Resource &resource) override { return resource.ref(); }
    Resource onDecode(const ResourceRef &ref) override {
        auto it = files.find(ref.digest);
        return Resource::fromRef(ref, it == files.end() ? std::filesystem::path() : it->second);
    }
};

// One background thread that encodes requests (hashing files may take a while).
class PrepWorker {
public:
    PrepWorker() : thread_([this] { run(); }) {}
    ~PrepWorker() {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable())
            thread_.join();
    }
    void post(std::function<void()> fn) {
        {
            std::lock_guard lock(mutex_);
            queue_.push_back(std::move(fn));
        }
        cv_.notify_one();
    }

private:
    void run() {
        for (;;) {
            std::function<void()> fn;
            {
                std::unique_lock lock(mutex_);
                cv_.wait(lock, [&] { return stop_ || !queue_.empty(); });
                if (queue_.empty())
                    return;
                fn = std::move(queue_.front());
                queue_.pop_front();
            }
            fn();
        }
    }
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    bool stop_ = false;
    std::thread thread_;
};

} // namespace

struct Peer::Impl : std::enable_shared_from_this<Peer::Impl> {
    struct ClientJob {
        std::shared_ptr<detail::JobCore> core;
        std::uint64_t wire = 0;
        Bytes request;
        std::map<std::string, Resource> resources;
        std::deque<std::string> toUpload;
        std::set<std::string> awaitingStored;
        bool uploading = false;
        bool called = false;
        bool inputEndSent = false;
        // Inputs wait, in order, until the resources they reference are on the host.
        struct PendingInput {
            Bytes payload;
            std::vector<std::string> digests;
        };
        std::deque<PendingInput> inputs;
        bool inputsBlocked = false;
        std::set<std::string> onHost; // digests the host confirmed
        std::vector<std::string> asked; // digests of the last BLOB_HAVE
        // downloads of produced resources
        Bytes resultPayload;
        std::vector<ResourceRef> produced;
        std::size_t downloadIndex = 0;
        std::uint64_t downloadOffset = 0;
        std::unique_ptr<std::ofstream> downloadFile;
        DownloadedResources downloaded;
        // A chunk that carries resources is held, with the frames after it, until they are downloaded.
        bool holding = false;
        bool downloadingForChunk = false;
        std::size_t fileCounter = 0;
        std::deque<net::Frame> held;
    };

    Runtime &rt;
    std::string name;
    std::string label;
    PeerOptions options;
    std::unique_ptr<net::IoThread> io = std::make_unique<net::IoThread>();
    PrepWorker prep;

    mutable std::mutex mutex;
    ConnectionStatus status;
    std::vector<RemoteCapability> capabilities; // last known
    bool capabilitiesKnown = false;
    bool want = false;
    bool shutDown = false;
    std::string servedFingerprint;
    std::uint16_t listenPort = 0;

    // network thread only
    std::shared_ptr<net::Connection> conn;
    std::shared_ptr<net::Listener> listener;
    std::uint64_t generation = 0;
    bool welcomed = false;
    bool announced = false;
    std::map<std::uint64_t, std::shared_ptr<ClientJob>> jobs;
    std::uint64_t nextWire = 1;
    std::deque<std::pair<std::shared_ptr<detail::JobCore>, std::shared_ptr<void>>> waiting;
    std::shared_ptr<void> retryTimer, handshakeTimer, pingTimer, announceTimer;
    std::chrono::milliseconds delay{1000};

    // Session resume (docs/DESIGN.md, section 10.6), network thread only.
    std::string sessionId, resumeKey;
    std::uint32_t graceMs = 0;
    bool resuming = false;
    std::chrono::steady_clock::time_point resumeDeadline;
    std::uint64_t outCount = 0, inCount = 0, lastAckSent = 0;
    std::deque<std::pair<std::uint64_t, Bytes>> outBuffer;
    std::shared_ptr<void> ackTimer;

    static bool replayableToHost(net::MessageType t) {
        switch (t) {
        case net::MessageType::call: case net::MessageType::input: case net::MessageType::inputEnd:
        case net::MessageType::cancel: case net::MessageType::blobHave:
            return true;
        default:
            return false;
        }
    }
    static bool replayableFromHost(net::MessageType t) {
        switch (t) {
        case net::MessageType::accepted: case net::MessageType::chunk: case net::MessageType::progress:
        case net::MessageType::result: case net::MessageType::error: case net::MessageType::blobHaveReply:
        case net::MessageType::blobStored:
            return true;
        default:
            return false;
        }
    }

    // Sends a job frame; the replayable ones are numbered and kept until the host acknowledges them.
    void sendJob(const net::Frame &frame, net::Priority priority = net::Priority::job,
                 std::function<void()> written = {}) {
        Bytes bytes = net::encodeFrame(frame);
        if (replayableToHost(frame.type)) {
            ++outCount;
            outBuffer.emplace_back(outCount, bytes);
        }
        if (conn)
            conn->send(std::move(bytes), priority, std::move(written));
    }

    void prune(std::uint64_t received) {
        while (!outBuffer.empty() && outBuffer.front().first <= received)
            outBuffer.pop_front();
    }

    void scheduleAck() {
        auto self = shared_from_this();
        const auto gen = generation;
        ackTimer = io->schedule(std::chrono::milliseconds(1000), [self, gen] {
            if (gen != self->generation || !self->conn)
                return;
            self->sendAck();
            self->scheduleAck();
        });
    }

    void sendAck() {
        if (!conn || inCount == lastAckSent)
            return;
        lastAckSent = inCount;
        conn->sendFrame(net::makeFrame(net::MessageType::ack, 0, net::AckMeta{inCount}), net::Priority::control);
    }

    void resetSession() {
        sessionId.clear();
        resumeKey.clear();
        resuming = false;
        outCount = inCount = lastAckSent = 0;
        outBuffer.clear();
    }

    void failInFlight(const Error &error) {
        auto inFlight = std::move(jobs);
        jobs.clear();
        for (auto &[wire, job] : inFlight)
            job->core->fail(error);
    }

    // The host kept our session: send what it missed and restart interrupted transfers.
    void onResumed(std::uint64_t hostReceived) {
        resuming = false;
        prune(hostReceived);
        for (auto &[index, bytes] : outBuffer)
            conn->send(bytes, net::Priority::job);
        for (auto &[wire, job] : jobs) {
            if (!job->awaitingStored.empty()) {
                job->toUpload.assign(job->awaitingStored.begin(), job->awaitingStored.end());
                job->uploading = false;
                uploadNext(job);
            }
            if (!job->produced.empty() && job->downloadIndex < job->produced.size())
                downloadNext(job);
        }
        setState(ConnectionState::connected, std::nullopt, "session resumed, running jobs kept");
    }

    Impl(Runtime &r, std::string n, PeerOptions o)
        : rt(r), name(std::move(n)), label("peer:" + name), options(std::move(o)) {}

    std::string endpoint() const {
        if (!options.url.empty())
            return options.url;
        if (!options.relay.empty())
            return "relay " + options.relay + " room " + options.room.substr(0, std::min<std::size_t>(6, options.room.size())) + "...";
        if (!options.listen.empty())
            return options.listen;
        return {};
    }

    net::ConnectOptions connectOptions() const {
        net::ConnectOptions o;
        o.tls.fingerprint = options.fingerprint;
        o.tls.caFile = options.caFile;
        o.tls.insecureSkipVerify = options.insecureSkipVerify;
        return o;
    }

    void setState(ConnectionState state, std::optional<Error> error = std::nullopt, std::string message = {},
                  bool announce = true) {
        ConnectionEvent event;
        {
            std::lock_guard lock(mutex);
            status.state = state;
            if (status.endpoint.empty())
                status.endpoint = endpoint();
            if (error)
                status.lastError = error;
            if (state != ConnectionState::connected)
                status.remote.reset();
            if (state == ConnectionState::disconnected || state == ConnectionState::listening)
                status.latencyMs = -1;
            event.source = label;
            event.status = status;
            event.message = std::move(message);
        }
        if (announce)
            rt.publish(std::move(event));
    }

    // ---- connection lifecycle (network thread) ---------------------------------------------

    void begin() {
        {
            std::lock_guard lock(mutex);
            if (shutDown)
                return;
            want = true;
            status.attempt = 0;
            status.lastError.reset();
            // Set now, not when the network thread gets to attempt(): a job started right
            // after connect() must see a connection in progress (and wait connectWaitMs for
            // it), not a disconnected peer that sends it straight to the fallback.
            if (status.state == ConnectionState::disconnected || status.state == ConnectionState::failed)
                status.state = options.listen.empty() ? ConnectionState::connecting : ConnectionState::listening;
        }
        io->post([self = shared_from_this()] { self->attempt(); });
    }

    void attempt() {
        {
            std::lock_guard lock(mutex);
            if (!want || shutDown)
                return;
        }
        if (resuming && std::chrono::steady_clock::now() > resumeDeadline) {
            failInFlight(Error{ErrorCode::connectionLost, "the connection to the host could not be restored in time",
                               label});
            resetSession();
        }
        if (conn)
            return;
        const std::uint64_t gen = ++generation;
        auto self = shared_from_this();
        if (!options.listen.empty()) {
            if (!listener) {
                auto hp = net::parseHostPort(options.listen, 7777);
                if (!hp) {
                    fail(hp.error());
                    return;
                }
                net::ServerTls tls;
                tls.enabled = options.tls;
                tls.certFile = options.certFile;
                tls.keyFile = options.keyFile;
                // Persistent, so that the fingerprint the host pins stays valid across runs.
                tls.certDirectory =
                    options.certDirectory.empty()
                        ? (std::filesystem::path(net::defaultCertificateDirectory(rt.options().appId)) /
                           ("peer-" + name))
                              .string()
                        : options.certDirectory;
                if (tls.enabled && tls.certFile.empty()) {
                    auto files = net::ensureSelfSignedCertificate(tls.certDirectory, "cyeip-" + name);
                    if (files) {
                        std::lock_guard lock(mutex);
                        servedFingerprint = files->fingerprint;
                    }
                }
                if (!tls.enabled && !net::isLoopback(hp->first)) {
                    fail(Error{ErrorCode::permissionDenied,
                               "refusing to wait for a host without TLS on " + options.listen});
                    return;
                }
                std::weak_ptr<Impl> weak = self;
                auto made = net::Listener::listen(*io, hp->first, hp->second, tls,
                                                  [weak](std::shared_ptr<net::Connection> c) {
                                                      if (auto s = weak.lock())
                                                          s->io->post([s, c] { s->onIncoming(c); });
                                                  });
                if (!made) {
                    fail(made.error());
                    return;
                }
                listener = *made;
                {
                    std::lock_guard lock(mutex);
                    listenPort = listener->port();
                    status.endpoint = listener->address() + (listener->secure() ? " (TLS)" : "");
                }
            }
            std::string fp;
            {
                std::lock_guard lock(mutex);
                fp = servedFingerprint;
            }
            setState(ConnectionState::listening, std::nullopt,
                     fp.empty() ? std::string("waiting for the host to connect")
                                : "waiting for the host to connect, certificate " + fp);
            return;
        }
        std::uint32_t attemptNumber;
        {
            std::lock_guard lock(mutex);
            attemptNumber = status.attempt;
        }
        setState(attemptNumber ? ConnectionState::reconnecting : ConnectionState::connecting, std::nullopt, {},
                 attemptNumber == 0);
        auto onConnected = [self, gen](Result<std::shared_ptr<net::Connection>> r) {
            self->io->post([self, gen, r = std::move(r)]() mutable {
                if (gen != self->generation)
                    return;
                if (!r) {
                    self->retryLater(r.error());
                    return;
                }
                self->onTransport(std::move(r).value());
            });
        };
        if (!options.url.empty()) {
            auto url = net::parseUrl(options.url);
            if (!url) {
                fail(url.error());
                return;
            }
            net::connect(*io, *url, connectOptions(), onConnected);
        } else if (!options.relay.empty()) {
            auto url = net::parseUrl(options.relay);
            if (!url) {
                fail(url.error());
                return;
            }
            if (options.room.empty()) {
                fail(Error{ErrorCode::invalidArgument, "a relay needs a room"});
                return;
            }
            if (options.endToEnd) {
                net::IoThread *ioPtr = io.get();
                const std::string token = options.token;
                net::joinRelay(*io, *url, options.room, connectOptions(),
                               [ioPtr, token, onConnected](Result<std::shared_ptr<net::Connection>> r) {
                                   if (!r) {
                                       onConnected(std::move(r));
                                       return;
                                   }
                                   net::secureClient(*ioPtr, *r, token, onConnected);
                               });
            } else {
                net::joinRelay(*io, *url, options.room, connectOptions(), onConnected);
            }
        } else {
            fail(Error{ErrorCode::invalidArgument, "peer '" + name + "' has no url, relay or listen address"});
        }
    }

    void onIncoming(std::shared_ptr<net::Connection> c) {
        if (conn || !want) {
            c->sendFrame(net::makeFrame(net::MessageType::reject, 0,
                                        net::ErrorMeta{"resourceExhausted", "a host is already connected"}),
                         net::Priority::control);
            c->close("already connected");
            return;
        }
        ++generation;
        onTransport(std::move(c));
    }

    void onTransport(std::shared_ptr<net::Connection> c) {
        conn = std::move(c);
        welcomed = false;
        announced = false;
        const std::uint64_t gen = generation;
        auto self = shared_from_this();
        conn->start(
            [self, gen](Bytes &&message) {
                if (gen == self->generation)
                    self->onMessage(std::move(message));
            },
            [self, gen](const Error &error) {
                self->io->post([self, gen, error] {
                    if (gen == self->generation)
                        self->onClosed(error);
                });
            });
        setState(ConnectionState::authenticating, std::nullopt, {}, false);
        net::HelloMeta hello;
        hello.app = rt.options().appId;
        hello.appVersion = rt.options().appVersion;
        hello.token = options.token;
        hello.features = {"blobs", "resume"};
        if (resuming && !sessionId.empty())
            hello.resume = net::ResumeMeta{sessionId, resumeKey, inCount};
        conn->sendFrame(net::makeFrame(net::MessageType::hello, 0, hello), net::Priority::control);
        handshakeTimer = io->schedule(std::chrono::milliseconds(options.handshakeTimeoutMs), [self, gen] {
            if (gen == self->generation && !self->welcomed && self->conn)
                self->conn->close("handshake timeout");
        });
    }

    void onClosed(const Error &error) {
        conn.reset();
        handshakeTimer.reset();
        pingTimer.reset();
        announceTimer.reset();
        ackTimer.reset();
        const bool wasWelcomed = welcomed;
        welcomed = false;
        bool keep = false;
        {
            std::lock_guard lock(mutex);
            keep = want && status.state != ConnectionState::failed;
        }
        if (keep && wasWelcomed && !sessionId.empty() && graceMs > 0 && (!jobs.empty() || !outBuffer.empty())) {
            if (!resuming) {
                resuming = true;
                // A little before the host gives up, to leave time for the handshake.
                resumeDeadline = std::chrono::steady_clock::now() +
                                 std::chrono::milliseconds(graceMs > 3000 ? graceMs - 2000 : graceMs);
            }
        } else if (!resuming) {
            failInFlight(Error{ErrorCode::connectionLost, "connection to the host was lost", label});
            resetSession();
        }
        ConnectionState state;
        {
            std::lock_guard lock(mutex);
            state = status.state;
        }
        if (state == ConnectionState::failed || !want)
            return;
        Error reason = error;
        if (!wasWelcomed && error.code == ErrorCode::connectionLost)
            reason = Error{ErrorCode::unavailable, "the host closed the connection during the handshake"};
        if (!options.listen.empty()) {
            setState(ConnectionState::listening, reason, "host disconnected");
            return;
        }
        retryLater(reason);
    }

    void retryLater(const Error &error) {
        if (error.code == ErrorCode::unauthenticated || error.code == ErrorCode::permissionDenied ||
            error.code == ErrorCode::versionMismatch || error.code == ErrorCode::invalidArgument) {
            fail(error);
            return;
        }
        {
            std::lock_guard lock(mutex);
            if (!want || shutDown)
                return;
            ++status.attempt;
        }
        setState(ConnectionState::reconnecting, error);
        auto self = shared_from_this();
        retryTimer = io->schedule(delay, [self] { self->attempt(); });
        delay = std::min(delay * 2, std::chrono::milliseconds(options.reconnectMaxMs));
    }

    void fail(const Error &error) {
        {
            std::lock_guard lock(mutex);
            want = false;
        }
        if (conn)
            conn->close(error.message);
        conn.reset();
        failInFlight(Error{ErrorCode::connectionLost, "peer " + name + " failed: " + error.message, label});
        resetSession();
        failWaiting(Error{error.code == ErrorCode::unauthenticated ? ErrorCode::unauthenticated : ErrorCode::unavailable,
                          "peer " + name + " failed: " + error.message, label});
        setState(ConnectionState::failed, error);
    }

    void failWaiting(const Error &error) {
        auto list = std::move(waiting);
        waiting.clear();
        for (auto &[core, timer] : list)
            core->fail(error);
    }

    void stop(bool shutting) {
        {
            std::lock_guard lock(mutex);
            want = false;
            if (shutting)
                shutDown = true;
        }
        ++generation;
        retryTimer.reset();
        handshakeTimer.reset();
        pingTimer.reset();
        announceTimer.reset();
        if (listener) {
            listener->close();
            listener.reset();
        }
        if (conn) {
            conn->sendFrame(net::makeFrame(net::MessageType::bye, 0, net::ByeMeta{"client disconnect"}),
                            net::Priority::control);
            conn->close("disconnect");
            conn.reset();
        }
        ackTimer.reset();
        failInFlight(Error{ErrorCode::unavailable, "peer " + name + " disconnected", label});
        resetSession();
        failWaiting(Error{ErrorCode::unavailable, "peer " + name + " disconnected", label});
        delay = std::chrono::milliseconds(1000);
        setState(ConnectionState::disconnected, std::nullopt, {}, !shutting);
    }

    // ---- messages (network thread) ----------------------------------------------------------

    void onMessage(Bytes &&message) {
        auto frame = net::decodeFrame(message);
        if (!frame) {
            conn->close("invalid frame from host");
            return;
        }
        if (welcomed && replayableFromHost(frame->type) && ++inCount - lastAckSent >= 32)
            sendAck();
        if (frame->job == 0) {
            onConnectionFrame(*frame);
            return;
        }
        auto it = jobs.find(frame->job);
        if (it == jobs.end())
            return; // job finished or cancelled meanwhile
        auto job = it->second; // keep it alive: handling the frame may remove it from the table
        onJobFrame(job, *frame);
    }

    void onConnectionFrame(const net::Frame &frame) {
        switch (frame.type) {
        case net::MessageType::welcome: {
            auto meta = net::readMeta<net::WelcomeMeta>(frame);
            if (!meta) {
                conn->close("invalid WELCOME");
                return;
            }
            if (meta->protocol != net::protocolVersion) {
                fail(Error{ErrorCode::versionMismatch, "host speaks protocol " + std::to_string(meta->protocol)});
                return;
            }
            if (meta->app != rt.options().appId) {
                fail(Error{ErrorCode::permissionDenied, "host serves " + meta->app + ", not " + rt.options().appId});
                return;
            }
            welcomed = true;
            handshakeTimer.reset();
            delay = std::chrono::milliseconds(1000);
            const bool wasResuming = resuming;
            if (meta->resumed && wasResuming) {
                // continues below, then replays
            } else {
                if (wasResuming)
                    failInFlight(Error{ErrorCode::connectionLost,
                                       "the host no longer had the session (restarted or expired)", label});
                resetSession();
            }
            sessionId = meta->session;
            resumeKey = meta->resumeKey;
            graceMs = meta->resumeGraceMs;
            RemoteInfo remote;
            remote.app = meta->app;
            remote.appVersion = meta->appVersion;
            remote.protocol = meta->protocol;
            remote.machine = meta->machine;
            remote.capabilities = meta->capabilities;
            {
                std::lock_guard lock(mutex);
                capabilities = meta->capabilities;
                capabilitiesKnown = true;
                status.state = ConnectionState::connected;
                status.remote = remote;
                status.attempt = 0;
                status.lastError.reset();
                if (conn)
                    status.endpoint = endpoint().empty() ? conn->remoteAddress() : endpoint();
            }
            sendPing();
            scheduleAck();
            if (meta->resumed && wasResuming) {
                announced = true;
                onResumed(meta->received);
            } else {
                auto self = shared_from_this();
                announceTimer = io->schedule(std::chrono::milliseconds(2000), [self] { self->announce(); });
            }
            flushWaiting();
            break;
        }
        case net::MessageType::reject: {
            auto meta = net::readMeta<net::ErrorMeta>(frame);
            Error error = meta ? net::toError(*meta) : Error{ErrorCode::permissionDenied, "rejected by the host"};
            error.provider = label;
            if (error.code == ErrorCode::resourceExhausted) {
                if (conn)
                    conn->close("rejected");
                return; // onClosed() retries later
            }
            fail(error);
            break;
        }
        case net::MessageType::pong: {
            auto meta = net::readMeta<net::PingMeta>(frame);
            if (meta) {
                std::lock_guard lock(mutex);
                status.latencyMs = static_cast<std::int32_t>((nowMicros() - meta->time) / 1000);
            }
            announce();
            break;
        }
        case net::MessageType::ping:
            conn->sendFrame(net::Frame{net::MessageType::pong, 0, 0, frame.meta, {}}, net::Priority::control);
            break;
        case net::MessageType::ack:
            if (auto meta = net::readMeta<net::AckMeta>(frame))
                prune(meta->received);
            break;
        case net::MessageType::bye:
            if (conn)
                conn->close("host said goodbye");
            break;
        default:
            break;
        }
    }

    void announce() {
        if (announced || !welcomed)
            return;
        announced = true;
        announceTimer.reset();
        setState(ConnectionState::connected);
    }

    void sendPing() {
        if (!conn)
            return;
        conn->sendFrame(net::makeFrame(net::MessageType::ping, 0, net::PingMeta{nowMicros()}), net::Priority::control);
        auto self = shared_from_this();
        const auto gen = generation;
        pingTimer = io->schedule(std::chrono::milliseconds(options.pingIntervalMs), [self, gen] {
            if (gen == self->generation)
                self->sendPing();
        });
    }

    // ---- jobs ---------------------------------------------------------------------------------

    void submit(std::shared_ptr<detail::JobCore> core) {
        ConnectionState state;
        bool wanted;
        {
            std::lock_guard lock(mutex);
            state = status.state;
            wanted = want;
        }
        if (welcomed && conn) {
            prepare(std::move(core));
            return;
        }
        if (!wanted || state == ConnectionState::failed || state == ConnectionState::disconnected) {
            core->fail(Error{ErrorCode::unavailable, "peer " + name + " is " + std::string(toString(state)), label});
            return;
        }
        auto self = shared_from_this();
        std::weak_ptr<detail::JobCore> weak = core;
        auto timer = io->schedule(std::chrono::milliseconds(options.connectWaitMs), [self, weak] {
            auto c = weak.lock();
            if (!c)
                return;
            for (auto it = self->waiting.begin(); it != self->waiting.end(); ++it) {
                if (it->first == c) {
                    self->waiting.erase(it);
                    c->fail(Error{ErrorCode::unavailable, "peer " + self->name + " did not connect in time", self->label});
                    return;
                }
            }
        });
        waiting.emplace_back(std::move(core), std::move(timer));
    }

    void flushWaiting() {
        auto list = std::move(waiting);
        waiting.clear();
        for (auto &[core, timer] : list)
            prepare(core);
    }

    // Encodes the request off the network thread, then sends it.
    void prepare(std::shared_ptr<detail::JobCore> core) {
        auto self = shared_from_this();
        prep.post([self, core] {
            auto job = std::make_shared<ClientJob>();
            job->core = core;
            CollectResources collect;
            {
                detail::ScopedResourceContext scope(&collect);
                auto bytes = core->binding().encodeRequest(core->request());
                if (!bytes) {
                    core->fail(Error{ErrorCode::invalidArgument, bytes.error().message, self->label});
                    return;
                }
                job->request = std::move(bytes).value();
            }
            job->resources = std::move(collect.found);
            self->io->post([self, job] { self->dispatch(job); });
        });
    }

    void dispatch(const std::shared_ptr<ClientJob> &job) {
        if (!conn || !welcomed) {
            job->core->fail(Error{ErrorCode::connectionLost, "connection to the host was lost", label});
            return;
        }
        if (job->core->cancelRequested()) {
            job->core->fail(Error{ErrorCode::cancelled, "job cancelled", label});
            return;
        }
        job->wire = nextWire;
        nextWire += 2;
        jobs[job->wire] = job;
        std::weak_ptr<Impl> weak = shared_from_this();
        const std::uint64_t wire = job->wire;
        const std::uint64_t gen = generation;
        job->core->setCancelHandler([weak, wire, gen] {
            if (auto self = weak.lock())
                self->io->post([self, wire, gen] {
                    if (gen == self->generation && self->conn && self->jobs.count(wire))
                        self->sendJob(net::Frame{net::MessageType::cancel, 0, wire, {}, {}}, net::Priority::job);
                });
        });
        if (job->resources.empty()) {
            sendCall(job);
            return;
        }
        job->core->setPreparing();
        std::vector<std::string> digests;
        for (auto &[digest, r] : job->resources)
            digests.push_back(digest);
        askHost(job, std::move(digests));
    }

    void askHost(const std::shared_ptr<ClientJob> &job, std::vector<std::string> digests) {
        job->asked = digests;
        net::BlobListMeta have;
        have.digests = std::move(digests);
        sendJob(net::makeFrame(net::MessageType::blobHave, job->wire, have));
    }

    // Every pending upload is confirmed: send the call, or the inputs that waited.
    void afterUploads(const std::shared_ptr<ClientJob> &job) {
        if (!job->called) {
            sendCall(job);
            return;
        }
        job->inputsBlocked = false;
        pumpInputs(job);
    }

    void sendCall(const std::shared_ptr<ClientJob> &job) {
        net::CallMeta call;
        call.capability = job->core->binding().name;
        call.major = job->core->binding().version.major;
        call.minor = job->core->binding().version.minor;
        for (auto &[digest, r] : job->resources)
            call.resources.push_back(digest);
        sendJob(net::makeFrame(net::MessageType::call, job->wire, call, std::move(job->request)));
        job->request.clear();
        job->called = true;
        if (hasInputs(job->core->binding().shape)) {
            std::weak_ptr<Impl> weak = shared_from_this();
            const std::uint64_t wire = job->wire;
            job->core->setInputHandler([weak, wire] {
                if (auto self = weak.lock())
                    self->io->post([self, wire] { self->flushInputs(wire); });
            });
            flushInputs(job->wire);
        }
    }

    void flushInputs(std::uint64_t wire) {
        auto it = jobs.find(wire);
        if (it == jobs.end() || !conn)
            return;
        auto job = it->second;
        while (auto input = job->core->tryPopInput()) {
            CollectResources collect;
            Result<Bytes> bytes = Error{ErrorCode::internal, "not encoded"};
            {
                detail::ScopedResourceContext scope(&collect);
                bytes = job->core->binding().encodeInput(*input);
            }
            if (!bytes)
                continue;
            ClientJob::PendingInput pending{std::move(bytes).value(), {}};
            for (auto &[digest, resource] : collect.found) {
                job->resources.emplace(digest, resource);
                pending.digests.push_back(digest);
            }
            job->inputs.push_back(std::move(pending));
        }
        pumpInputs(job);
    }

    void pumpInputs(const std::shared_ptr<ClientJob> &job) {
        if (!conn || !job->called)
            return;
        while (!job->inputs.empty() && !job->inputsBlocked) {
            auto &front = job->inputs.front();
            std::vector<std::string> missing;
            for (const auto &d : front.digests)
                if (!job->onHost.count(d))
                    missing.push_back(d);
            if (!missing.empty()) {
                job->inputsBlocked = true;
                askHost(job, std::move(missing));
                return;
            }
            sendJob(net::Frame{net::MessageType::input, 0, job->wire, {}, std::move(front.payload)});
            job->inputs.pop_front();
        }
        if (job->inputs.empty() && job->core->inputClosed() && !job->inputEndSent) {
            job->inputEndSent = true;
            sendJob(net::Frame{net::MessageType::inputEnd, 0, job->wire, {}, {}});
        }
    }

    void uploadNext(const std::shared_ptr<ClientJob> &job) {
        if (job->toUpload.empty()) {
            job->uploading = false;
            if (job->awaitingStored.empty())
                afterUploads(job);
            return;
        }
        job->uploading = true;
        const std::string digest = job->toUpload.front();
        job->toUpload.pop_front();
        uploadChunk(job, digest, 0);
    }

    void uploadChunk(const std::shared_ptr<ClientJob> &job, const std::string &digest, std::uint64_t offset) {
        if (!conn || !jobs.count(job->wire))
            return;
        const Resource &resource = job->resources[digest];
        const std::uint64_t total = resource.size();
        Bytes chunk(static_cast<std::size_t>(std::min<std::uint64_t>(net::blobChunkBytes, total - offset)));
        auto read = resource.read(offset, chunk);
        if (!read) {
            jobs.erase(job->wire);
            job->core->fail(Error{ErrorCode::invalidArgument, read.error().message, label});
            return;
        }
        chunk.resize(*read);
        const std::uint64_t next = offset + chunk.size();
        auto self = shared_from_this();
        const auto gen = generation;
        conn->sendFrame(net::makeFrame(net::MessageType::blobPut, job->wire, net::BlobChunkMeta{digest, offset, total},
                                       std::move(chunk)),
                        net::Priority::bulk, [self, job, digest, next, total, gen] {
                            if (gen != self->generation)
                                return;
                            if (next < total)
                                self->uploadChunk(job, digest, next);
                            else
                                self->uploadNext(job);
                        });
        if (total > 0)
            job->core->emitProgress(Progress{-1.0f, "uploading", resource.name()});
    }

    void finishJob(std::uint64_t wire) { jobs.erase(wire); }

    void onJobFrame(const std::shared_ptr<ClientJob> &job, const net::Frame &frame) {
        auto &core = job->core;
        const auto &binding = core->binding();
        if (job->holding && frame.type != net::MessageType::blobData && frame.type != net::MessageType::blobStored &&
            frame.type != net::MessageType::blobHaveReply) {
            job->held.push_back(frame);
            return;
        }
        switch (frame.type) {
        case net::MessageType::blobHaveReply: {
            auto meta = net::readMeta<net::BlobListMeta>(frame);
            std::set<std::string> present;
            if (meta)
                present.insert(meta->digests.begin(), meta->digests.end());
            for (const auto &digest : job->asked) {
                if (present.count(digest)) {
                    job->onHost.insert(digest);
                } else if (!job->awaitingStored.count(digest)) {
                    job->toUpload.push_back(digest);
                    job->awaitingStored.insert(digest);
                }
            }
            if (!job->uploading)
                uploadNext(job);
            break;
        }
        case net::MessageType::blobStored: {
            auto meta = net::readMeta<net::BlobStoredMeta>(frame);
            if (!meta)
                break;
            if (!meta->ok) {
                finishJob(job->wire);
                core->fail(Error{ErrorCode::invalidArgument, "upload refused: " + meta->message, label});
                break;
            }
            job->awaitingStored.erase(meta->digest);
            job->onHost.insert(meta->digest);
            if (job->awaitingStored.empty() && !job->uploading)
                afterUploads(job);
            break;
        }
        case net::MessageType::accepted:
            core->setRunning(label);
            break;
        case net::MessageType::chunk: {
            if (!binding.decodeChunk)
                break;
            auto meta = frame.meta.empty() ? Result<net::ChunkMeta>(net::ChunkMeta{}) : net::readMeta<net::ChunkMeta>(frame);
            if (meta && !meta->resources.empty()) {
                job->holding = true;
                job->downloadingForChunk = true;
                job->held.push_front(frame);
                job->produced = meta->resources;
                job->downloadIndex = 0;
                downloadNext(job);
                break;
            }
            auto chunk = binding.decodeChunk(frame.payload);
            if (chunk)
                core->emitChunk(std::move(chunk).value());
            break;
        }
        case net::MessageType::progress: {
            auto meta = net::readMeta<net::ProgressMeta>(frame);
            if (meta)
                core->emitProgress(Progress{meta->fraction, meta->stage, meta->message});
            break;
        }
        case net::MessageType::error: {
            auto meta = net::readMeta<net::ErrorMeta>(frame);
            Error error = meta ? net::toError(*meta) : Error{ErrorCode::providerError, "host error"};
            error.provider = label;
            finishJob(job->wire);
            core->fail(std::move(error));
            break;
        }
        case net::MessageType::result: {
            auto meta = net::readMeta<net::ResultMeta>(frame);
            job->resultPayload = frame.payload;
            if (meta)
                job->produced = meta->resources;
            if (job->produced.empty())
                completeJob(job);
            else
                downloadNext(job);
            break;
        }
        case net::MessageType::blobData:
            onBlobData(job, frame);
            break;
        default:
            break;
        }
    }

    void downloadNext(const std::shared_ptr<ClientJob> &job) {
        if (job->downloadIndex >= job->produced.size()) {
            if (job->downloadingForChunk)
                releaseChunk(job);
            else
                completeJob(job);
            return;
        }
        const auto &ref = job->produced[job->downloadIndex];
        const auto path = job->core->outputDirectory() / safeFileName(ref, job->fileCounter++);
        job->downloadFile = std::make_unique<std::ofstream>(path, std::ios::binary | std::ios::trunc);
        job->downloadOffset = 0;
        job->downloaded.files[ref.digest] = path;
        job->core->emitProgress(Progress{-1.0f, "downloading", ref.name});
        conn->sendFrame(net::makeFrame(net::MessageType::blobGet, job->wire, net::BlobGetMeta{ref.digest}),
                        net::Priority::job);
    }

    void onBlobData(const std::shared_ptr<ClientJob> &job, const net::Frame &frame) {
        auto meta = net::readMeta<net::BlobChunkMeta>(frame);
        if (!meta || job->downloadIndex >= job->produced.size() || !job->downloadFile)
            return;
        const auto &ref = job->produced[job->downloadIndex];
        if (meta->digest != ref.digest || meta->offset != job->downloadOffset) {
            finishJob(job->wire);
            job->core->fail(Error{ErrorCode::internal, "unexpected resource data from the host", label});
            return;
        }
        job->downloadFile->write(frame.payload.data(), static_cast<std::streamsize>(frame.payload.size()));
        job->downloadOffset += frame.payload.size();
        if (job->downloadOffset < meta->total)
            return;
        job->downloadFile.reset();
        const auto path = job->downloaded.files[ref.digest];
        auto digest = sha256DigestOfFile(path);
        if (!digest || *digest != ref.digest) {
            finishJob(job->wire);
            job->core->fail(Error{ErrorCode::internal, "downloaded resource " + ref.name + " is corrupted", label});
            return;
        }
        ++job->downloadIndex;
        downloadNext(job);
    }

    // The resources of a held chunk are here: deliver it, then the frames that waited behind it.
    void releaseChunk(const std::shared_ptr<ClientJob> &job) {
        job->holding = false;
        job->downloadingForChunk = false;
        job->produced.clear();
        job->downloadIndex = 0;
        if (job->held.empty())
            return;
        const net::Frame first = std::move(job->held.front());
        job->held.pop_front();
        {
            detail::ScopedResourceContext scope(&job->downloaded);
            auto chunk = job->core->binding().decodeChunk(first.payload);
            if (chunk)
                job->core->emitChunk(std::move(chunk).value());
        }
        auto rest = std::move(job->held);
        job->held.clear();
        for (auto &frame : rest) {
            if (!jobs.count(job->wire))
                break;
            onJobFrame(job, frame);
        }
    }

    void completeJob(const std::shared_ptr<ClientJob> &job) {
        finishJob(job->wire);
        detail::ScopedResourceContext scope(&job->downloaded);
        auto result = job->core->binding().decodeResult(job->resultPayload);
        if (!result) {
            job->core->fail(Error{ErrorCode::invalidArgument, "cannot decode the result: " + result.error().message, label});
            return;
        }
        job->core->complete(std::move(result).value());
    }
};

// ---------------------------------------------------------------------------------------
// Peer
// ---------------------------------------------------------------------------------------

Peer::Peer(Runtime &runtime, std::string name, PeerOptions options)
    : impl_(std::make_shared<Impl>(runtime, std::move(name), std::move(options))) {
    impl_->status.endpoint = impl_->endpoint();
}

Peer::~Peer() {
    shutdown();
}

const std::string &Peer::name() const {
    return impl_->name;
}
const PeerOptions &Peer::options() const {
    return impl_->options;
}

void Peer::connect() {
    impl_->begin();
}

void Peer::disconnect() {
    auto impl = impl_;
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    impl->io->post([impl, done] {
        impl->stop(false);
        done->set_value();
    });
    finished.wait_for(std::chrono::seconds(5));
}

ConnectionStatus Peer::connection() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->status;
}

std::string Peer::fingerprint() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->servedFingerprint;
}

std::uint16_t Peer::listeningPort() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->listenPort;
}

std::string Peer::label() const {
    return impl_->label;
}

ProviderStatus Peer::status() const {
    std::lock_guard lock(impl_->mutex);
    ProviderStatus s;
    s.label = impl_->label;
    s.available = impl_->status.state == ConnectionState::connected;
    s.connection = impl_->status;
    ConnectionEvent e;
    e.source = impl_->label;
    e.status = impl_->status;
    s.summary = describe(e);
    return s;
}

Support Peer::supports(const CapabilityBinding &capability) const {
    if (capability.placement == Placement::localOnly)
        return Support::no;
    std::lock_guard lock(impl_->mutex);
    if (!impl_->want || impl_->status.state == ConnectionState::failed ||
        impl_->status.state == ConnectionState::disconnected)
        return Support::notReady;
    if (!impl_->capabilitiesKnown)
        return Support::yes;
    for (const auto &c : impl_->capabilities) {
        if (c.name == capability.name)
            return c.major == capability.version.major ? Support::yes : Support::incompatibleVersion;
    }
    return Support::no;
}

void Peer::start(std::shared_ptr<detail::JobCore> job) {
    auto impl = impl_;
    impl->io->post([impl, job = std::move(job)]() mutable { impl->submit(std::move(job)); });
}

void Peer::shutdown() {
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->shutDown)
            return;
        impl_->shutDown = true;
    }
    auto impl = impl_;
    auto done = std::make_shared<std::promise<bool>>();
    auto finished = done->get_future();
    impl->io->post([impl, done] {
        const bool wasConnected = impl->conn != nullptr;
        impl->stop(true);
        done->set_value(wasConnected);
    });
    // Leave the network thread a moment to deliver BYE and the close frame.
    if (finished.wait_for(std::chrono::seconds(5)) == std::future_status::ready && finished.get())
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    impl->io->stop();
}

Peer &addPeer(Runtime &runtime, const std::string &name, PeerOptions options) {
    const bool autoConnect = options.autoConnect;
    auto peer = std::make_shared<Peer>(runtime, name, std::move(options));
    Peer &ref = *peer;
    runtime.addProvider(peer);
    if (autoConnect)
        ref.connect();
    return ref;
}

Result<PeerOptions> parseOptions(Runtime &runtime, const rfl::Generic &section) {
    auto parsed = parseSection<PeerOptions>(section);
    if (!parsed)
        return parsed.error();
    PeerOptions o = std::move(parsed).value();
    for (std::string *secret : {&o.token, &o.room, &o.url, &o.relay}) {
        if (secret->empty())
            continue;
        auto value = runtime.resolveSecret(*secret);
        if (!value)
            return Error{ErrorCode::invalidArgument, "secret '" + *secret + "' is not set"};
        *secret = *value;
    }
    const int modes = int(!o.url.empty()) + int(!o.relay.empty()) + int(!o.listen.empty());
    if (modes != 1)
        return Error{ErrorCode::invalidArgument, "give exactly one of \"url\", \"relay\" or \"listen\""};
    return o;
}

void install(Runtime &runtime) {
    runtime.registerProviderFactory(
        "peer", [](Runtime &rt, const std::string &name, const rfl::Generic &section)
                    -> Result<std::shared_ptr<Provider>> {
            auto options = parseOptions(rt, section);
            if (!options)
                return options.error();
            const bool autoConnect = options->autoConnect;
            auto peer = std::make_shared<Peer>(rt, name, std::move(options).value());
            if (autoConnect)
                peer->connect();
            return std::shared_ptr<Provider>(peer);
        });
}

} // namespace cyeip::peer
