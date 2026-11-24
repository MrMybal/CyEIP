// Host side of the CyEIP protocol: authenticates clients and runs their jobs on
// the application's local provider.

#include <cyeip/Host.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace cyeip::host {

const ModuleInfo &moduleInfo() {
    static const ModuleInfo info{"Host", "Exposes local capabilities to the network", "M2", true};
    return info;
}

namespace {

std::string envOr(const char *name) {
#if defined(_MSC_VER)
    char *buffer = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&buffer, &size, name) != 0 || !buffer)
        return {};
    std::string out(buffer);
    std::free(buffer);
    return out;
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

std::string shapeName(Shape s) {
    switch (s) {
    case Shape::unary: return "unary";
    case Shape::serverStream: return "serverStream";
    case Shape::clientStream: return "clientStream";
    case Shape::bidiStream: return "bidiStream";
    }
    return "unary";
}

bool validDigest(const std::string &d) {
    if (d.size() != 71 || d.rfind("sha256:", 0) != 0)
        return false;
    return std::all_of(d.begin() + 7, d.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// Content-addressed store of uploaded and produced resources.
class BlobCache {
public:
    explicit BlobCache(std::filesystem::path dir, std::uint64_t maxBytes) : dir_(std::move(dir)), maxBytes_(maxBytes) {
        std::error_code ec;
        std::filesystem::create_directories(dir_, ec);
    }

    const std::filesystem::path &directory() const { return dir_; }

    bool has(const std::string &digest) {
        std::lock_guard lock(mutex_);
        auto it = entries_.find(digest);
        if (it == entries_.end())
            return false;
        std::error_code ec;
        if (!std::filesystem::exists(it->second.path, ec)) {
            entries_.erase(it);
            return false;
        }
        it->second.lastUse = ++clock_;
        return true;
    }

    std::filesystem::path path(const std::string &digest) {
        std::lock_guard lock(mutex_);
        auto it = entries_.find(digest);
        if (it == entries_.end())
            return {};
        it->second.lastUse = ++clock_;
        return it->second.path;
    }

    std::filesystem::path stagingPath(const std::string &digest, std::uint64_t session) const {
        return dir_ / (digest.substr(7) + "." + std::to_string(session) + ".part");
    }
    std::filesystem::path finalPath(const std::string &digest) const { return dir_ / digest.substr(7); }

    void add(const std::string &digest, const std::filesystem::path &path, std::uint64_t size, bool owned) {
        std::vector<std::filesystem::path> evict;
        {
            std::lock_guard lock(mutex_);
            auto &e = entries_[digest];
            if (e.owned && e.path != path)
                total_ -= std::min(total_, e.size);
            e = Entry{path, size, ++clock_, owned};
            if (owned)
                total_ += size;
            while (total_ > maxBytes_) {
                auto oldest = entries_.end();
                for (auto it = entries_.begin(); it != entries_.end(); ++it)
                    if (it->second.owned && it->first != digest &&
                        (oldest == entries_.end() || it->second.lastUse < oldest->second.lastUse))
                        oldest = it;
                if (oldest == entries_.end())
                    break;
                total_ -= std::min(total_, oldest->second.size);
                evict.push_back(oldest->second.path);
                entries_.erase(oldest);
            }
        }
        for (auto &p : evict) {
            std::error_code ec;
            std::filesystem::remove(p, ec);
        }
    }

private:
    struct Entry {
        std::filesystem::path path;
        std::uint64_t size = 0;
        std::uint64_t lastUse = 0;
        bool owned = true; // uploaded into the cache (evictable), or a job output
    };
    std::filesystem::path dir_;
    std::uint64_t maxBytes_;
    std::mutex mutex_;
    std::map<std::string, Entry> entries_;
    std::uint64_t total_ = 0;
    std::uint64_t clock_ = 0;
};

// Resolves request resources to cached files.
struct CacheResolve final : detail::ResourceCodecContext {
    BlobCache &cache;
    explicit CacheResolve(BlobCache &c) : cache(c) {}
    ResourceRef onEncode(const Resource &resource) override { return resource.ref(); }
    Resource onDecode(const ResourceRef &ref) override { return Resource::fromRef(ref, cache.path(ref.digest)); }
};

// Registers resources produced by a job so that the client can fetch them.
struct CollectProduced final : detail::ResourceCodecContext {
    BlobCache &cache;
    std::filesystem::path spill;
    std::vector<ResourceRef> produced;
    CollectProduced(BlobCache &c, std::filesystem::path s) : cache(c), spill(std::move(s)) {}
    ResourceRef onEncode(const Resource &resource) override {
        auto ref = resource.ref();
        if (ref.digest.empty() || !resource.available())
            return ref;
        if (!cache.has(ref.digest)) {
            if (resource.inMemory()) {
                auto path = cache.finalPath(ref.digest);
                if (resource.saveTo(path))
                    cache.add(ref.digest, path, resource.size(), true);
            } else {
                cache.add(ref.digest, resource.localPath(), resource.size(), false);
            }
        }
        if (std::none_of(produced.begin(), produced.end(), [&](const ResourceRef &r) { return r.digest == ref.digest; }))
            produced.push_back(ref);
        return ref;
    }
    Resource onDecode(const ResourceRef &ref) override { return Resource::fromRef(ref); }
};

} // namespace

std::string defaultCertificateDirectory(const std::string &appId) {
    namespace fs = std::filesystem;
    fs::path base;
#if defined(_WIN32)
    base = envOr("APPDATA");
#elif defined(__APPLE__)
    if (auto home = envOr("HOME"); !home.empty())
        base = fs::path(home) / "Library" / "Application Support";
#else
    base = envOr("XDG_CONFIG_HOME");
    if (base.empty())
        if (auto home = envOr("HOME"); !home.empty())
            base = fs::path(home) / ".config";
#endif
    if (base.empty()) {
        std::error_code ec;
        base = fs::temp_directory_path(ec);
    }
    std::string safe;
    for (char c : appId)
        safe += (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_') ? c : '_';
    return (base / "cyeip" / safe).string();
}

struct Host::Impl : std::enable_shared_from_this<Host::Impl> {
    class Session;

    Runtime &rt;
    HostOptions options;
    std::unique_ptr<net::IoThread> io;
    std::shared_ptr<detail::EventQueue> jobEvents = std::make_shared<detail::EventQueue>();
    std::unique_ptr<BlobCache> cache;

    mutable std::mutex mutex;
    bool started = false;
    bool stopping = false;
    std::string token, room, fingerprint;
    std::map<std::string, const CapabilityBinding *> exposed;
    std::shared_ptr<net::Listener> listener;
    std::shared_ptr<net::RelayRegistration> relay;
    std::set<std::shared_ptr<Session>> sessions;
    std::uint64_t nextSession = 1;
    std::shared_ptr<void> reverseRetry;
    std::chrono::milliseconds reverseDelay{1000};
    std::condition_variable stopCv;

    Impl(Runtime &r, HostOptions o) : rt(r), options(std::move(o)) {
        jobEvents->setDispatcher([](std::function<void()> fn) { fn(); });
    }

    void publish(ConnectionState state, std::string endpoint, std::string message, std::optional<Error> error = {}) {
        ConnectionEvent e;
        e.source = "host";
        e.status.state = state;
        e.status.endpoint = std::move(endpoint);
        e.status.lastError = std::move(error);
        e.message = std::move(message);
        rt.publish(std::move(e));
    }

    const CapabilityBinding *binding(const std::string &name) {
        std::lock_guard lock(mutex);
        auto it = exposed.find(name);
        return it == exposed.end() ? nullptr : it->second;
    }

    net::WelcomeMeta welcome() {
        net::WelcomeMeta w;
        w.app = rt.options().appId;
        w.appVersion = rt.options().appVersion;
        w.machine = currentMachine();
        for (auto &[k, v] : options.machineExtra)
            w.machine.extra[k] = v;
        w.limits.maxFrameBytes = options.limits.maxFrameBytes;
        w.limits.maxJobs = options.limits.maxJobsPerClient;
        w.limits.maxResourceBytes = options.limits.maxResourceBytes;
        std::lock_guard lock(mutex);
        for (auto &[name, b] : exposed)
            w.capabilities.push_back(RemoteCapability{b->name, b->version.major, b->version.minor, shapeName(b->shape)});
        return w;
    }

    void addSession(std::shared_ptr<net::Connection> conn, std::string via);
    std::shared_ptr<Session> findSession(const std::string &id);
    bool running() {
        std::lock_guard lock(mutex);
        return started && !stopping;
    }
    void removeSession(const std::shared_ptr<Session> &s) {
        std::lock_guard lock(mutex);
        sessions.erase(s);
    }

    void connectReverse() {
        {
            std::lock_guard lock(mutex);
            if (stopping)
                return;
        }
        auto url = net::parseUrl(options.connectTo);
        if (!url)
            return;
        net::ConnectOptions co;
        co.tls.fingerprint = options.fingerprint;
        co.tls.caFile = options.caFile;
        co.tls.insecureSkipVerify = options.insecureSkipVerify;
        auto self = shared_from_this();
        publish(ConnectionState::connecting, options.connectTo, "reverse connection");
        net::connect(*io, *url, co, [self](Result<std::shared_ptr<net::Connection>> r) {
            if (!r) {
                self->publish(ConnectionState::reconnecting, self->options.connectTo, "reverse connection failed",
                              r.error());
                self->scheduleReverse();
                return;
            }
            self->reverseDelay = std::chrono::milliseconds(1000);
            self->addSession(*r, "reverse connection to " + self->options.connectTo);
        });
    }

    void scheduleReverse() {
        std::lock_guard lock(mutex);
        if (stopping)
            return;
        auto self = shared_from_this();
        reverseRetry = io->schedule(reverseDelay, [self] { self->connectReverse(); });
        reverseDelay = std::min(reverseDelay * 2, std::chrono::milliseconds(30000));
    }
};

// One authenticated (or authenticating) client.
class Host::Impl::Session : public std::enable_shared_from_this<Session> {
public:
    Session(std::shared_ptr<Host::Impl> host, std::shared_ptr<net::Connection> conn, std::uint64_t id, std::string via)
        : host_(std::move(host)), conn_(std::move(conn)), id_(id), via_(std::move(via)) {}

    void begin() {
        auto self = shared_from_this();
        sessionId_ = net::randomSecret(12);
        resumeKey_ = net::randomSecret(24);
        attach(conn_);
        handshakeTimer_ = host_->io->schedule(std::chrono::milliseconds(host_->options.limits.handshakeTimeoutMs),
                                              [self] {
                                                  if (auto c = self->currentConnection(); c && !self->ready_)
                                                      c->close("handshake timeout");
                                              });
    }

    void close(const std::string &reason) {
        closing_ = true;
        graceTimer_.reset();
        if (auto c = currentConnection())
            c->close(reason);
        else
            finalClose(Error{ErrorCode::connectionLost, reason});
    }
    std::string remote() const {
        auto c = currentConnection();
        return c ? c->remoteAddress() : std::string("detached");
    }
    const std::string &sessionId() const { return sessionId_; }

    // A new connection continues this session (docs/DESIGN.md, section 10.6).
    bool resume(const std::shared_ptr<net::Connection> &conn, const net::ResumeMeta &meta) {
        if (!net::constantTimeEquals(resumeKey_, meta.key) || closing_ || finalClosed_)
            return false;
        std::shared_ptr<net::Connection> previous;
        {
            std::lock_guard lock(connMutex_);
            if (!resumable_)
                return false;
            previous = attached_ ? conn_ : nullptr;
            attached_ = false;
        }
        graceTimer_.reset();
        if (previous)
            previous->close("session resumed on another connection");
        for (auto &[digest, up] : uploads_) {
            up.file.reset();
            std::error_code ec;
            std::filesystem::remove(up.path, ec);
        }
        uploads_.clear();
        attach(conn);
        {
            std::lock_guard lock(connMutex_);
            auto welcome = host_->welcome();
            fillWelcome(welcome);
            welcome.resumed = true;
            welcome.received = inCount_;
            conn_->sendFrame(net::makeFrame(net::MessageType::welcome, 0, welcome), net::Priority::control);
            while (!buffer_.empty() && buffer_.front().first <= meta.received) {
                bufferBytes_ -= buffer_.front().second.size();
                buffer_.pop_front();
            }
            for (auto &[index, bytes] : buffer_)
                conn_->send(bytes, net::Priority::job);
        }
        host_->publish(ConnectionState::connected, {}, name() + " resumed its session");
        return true;
    }

private:
    struct Upload {
        std::uint64_t total = 0;
        std::uint64_t received = 0;
        std::filesystem::path path;
        std::unique_ptr<std::ofstream> file;
    };

    std::string name() const { return "client " + std::to_string(id_) + " (" + remote() + ")"; }

    std::shared_ptr<net::Connection> currentConnection() const {
        std::lock_guard lock(connMutex_);
        return attached_ ? conn_ : nullptr;
    }

    // Frames the client must not miss: numbered and kept until acknowledged.
    static bool replayable(net::MessageType t) {
        switch (t) {
        case net::MessageType::accepted: case net::MessageType::chunk: case net::MessageType::progress:
        case net::MessageType::result: case net::MessageType::error: case net::MessageType::blobHaveReply:
        case net::MessageType::blobStored:
            return true;
        default:
            return false;
        }
    }
    static bool replayableFromClient(net::MessageType t) {
        switch (t) {
        case net::MessageType::call: case net::MessageType::input: case net::MessageType::inputEnd:
        case net::MessageType::cancel: case net::MessageType::blobHave:
            return true;
        default:
            return false;
        }
    }

    void send(net::Frame frame, net::Priority p = net::Priority::job, std::function<void()> written = {}) {
        Bytes bytes = net::encodeFrame(frame);
        std::lock_guard lock(connMutex_);
        if (ready_ && replayable(frame.type)) {
            ++outCount_;
            if (resumable_) {
                bufferBytes_ += bytes.size();
                buffer_.emplace_back(outCount_, bytes);
                if (bufferBytes_ > maxResumeBuffer) {
                    resumable_ = false; // too much unacknowledged data: give up resuming this session
                    buffer_.clear();
                    bufferBytes_ = 0;
                }
            }
        }
        // Sent under the lock so that the wire order matches the numbering.
        if (attached_)
            conn_->send(std::move(bytes), p, std::move(written));
    }

    void fillWelcome(net::WelcomeMeta &w) const {
        w.session = sessionId_;
        w.resumeKey = resumeKey_;
        w.resumeGraceMs = host_->options.resumeGraceMs;
    }

    void attach(std::shared_ptr<net::Connection> conn) {
        std::uint64_t gen;
        {
            std::lock_guard lock(connMutex_);
            conn_ = std::move(conn);
            attached_ = true;
            gen = ++connGen_;
        }
        std::weak_ptr<Session> weak = shared_from_this();
        auto c = currentConnection();
        c->start(
            [weak, gen](Bytes &&m) {
                if (auto self = weak.lock(); self && gen == self->connGen_.load())
                    self->onMessage(std::move(m));
            },
            [weak, gen](const Error &e) {
                if (auto self = weak.lock(); self && gen == self->connGen_.load())
                    self->onClosed(e);
            });
    }

    void scheduleAck() {
        std::weak_ptr<Session> weak = shared_from_this();
        ackTimer_ = host_->io->schedule(std::chrono::milliseconds(1000), [weak] {
            auto self = weak.lock();
            if (!self || self->finalClosed_)
                return;
            self->sendAck();
            self->scheduleAck();
        });
    }

    void sendAck() {
        if (inCount_ == lastAckSent_)
            return;
        lastAckSent_ = inCount_;
        if (auto c = currentConnection())
            c->sendFrame(net::makeFrame(net::MessageType::ack, 0, net::AckMeta{inCount_}), net::Priority::control);
    }

    void sendError(std::uint64_t wire, const Error &error) {
        send(net::makeFrame(net::MessageType::error, wire, net::toMeta(error)));
    }

    void reject(ErrorCode code, const std::string &message) {
        host_->rt.log(LogLevel::warning, "host: refused " + name() + ": " + message);
        send(net::makeFrame(net::MessageType::reject, 0, net::ErrorMeta{std::string(toString(code)), message}),
             net::Priority::control);
        if (auto c = currentConnection())
            c->close(message);
    }

    void onMessage(Bytes &&message) {
        auto frame = net::decodeFrame(message, host_->options.limits.maxFrameBytes);
        auto conn = currentConnection();
        if (!conn)
            return;
        if (!frame) {
            conn->close("invalid frame");
            return;
        }
        if (!ready_) {
            if (frame->type != net::MessageType::hello) {
                conn->close("expected HELLO");
                return;
            }
            onHello(*frame);
            return;
        }
        if (replayableFromClient(frame->type) && ++inCount_ - lastAckSent_ >= 32)
            sendAck();
        switch (frame->type) {
        case net::MessageType::call: onCall(*frame); break;
        case net::MessageType::input: onInput(*frame); break;
        case net::MessageType::inputEnd:
            if (auto job = find(frame->job))
                job->closeInput();
            break;
        case net::MessageType::cancel:
            if (auto job = find(frame->job))
                job->cancel();
            break;
        case net::MessageType::blobHave: onBlobHave(*frame); break;
        case net::MessageType::blobPut: onBlobPut(*frame); break;
        case net::MessageType::blobGet: onBlobGet(*frame); break;
        case net::MessageType::ping:
            send(net::Frame{net::MessageType::pong, 0, 0, frame->meta, {}}, net::Priority::control);
            break;
        case net::MessageType::pong: break;
        case net::MessageType::ack:
            if (auto meta = net::readMeta<net::AckMeta>(*frame)) {
                std::lock_guard lock(connMutex_);
                while (!buffer_.empty() && buffer_.front().first <= meta->received) {
                    bufferBytes_ -= buffer_.front().second.size();
                    buffer_.pop_front();
                }
            }
            break;
        case net::MessageType::bye:
            bye_ = true;
            conn->close("client said goodbye");
            break;
        default: break;
        }
    }

    void onHello(const net::Frame &frame) {
        auto hello = net::readMeta<net::HelloMeta>(frame);
        if (!hello) {
            reject(ErrorCode::invalidArgument, "invalid HELLO");
            return;
        }
        if (std::find(hello->protocol.begin(), hello->protocol.end(), net::protocolVersion) == hello->protocol.end()) {
            reject(ErrorCode::versionMismatch, "this host speaks CyEIP protocol 1");
            return;
        }
        const auto &appId = host_->rt.options().appId;
        if (hello->app != appId) {
            reject(ErrorCode::permissionDenied, "this host serves " + appId + ", not " + hello->app);
            return;
        }
        if (host_->options.requireToken && !net::constantTimeEquals(host_->token, hello->token)) {
            reject(ErrorCode::unauthenticated, "host rejected the access token");
            return;
        }
        if (hello->resume) {
            auto previous = host_->findSession(hello->resume->session);
            auto conn = currentConnection();
            if (previous && previous.get() != this && conn) {
                handedOver_ = true;
                handshakeTimer_.reset();
                {
                    std::lock_guard lock(connMutex_);
                    attached_ = false;
                    ++connGen_; // this object no longer reacts to the connection
                }
                if (previous->resume(conn, *hello->resume)) {
                    host_->removeSession(shared_from_this());
                    return;
                }
                // Resume refused (expired, wrong key): continue as a new session.
                handedOver_ = false;
                attach(conn);
            }
        }
        if (clientsOverLimit()) {
            reject(ErrorCode::resourceExhausted, "too many clients");
            return;
        }
        ready_ = true;
        handshakeTimer_.reset();
        auto welcome = host_->welcome();
        fillWelcome(welcome);
        send(net::makeFrame(net::MessageType::welcome, 0, welcome), net::Priority::control);
        scheduleAck();
        host_->publish(ConnectionState::connected, {}, name() + " connected via " + via_ + " (" + hello->app + " " +
                                                         hello->appVersion + ")");
    }

    bool clientsOverLimit() {
        std::lock_guard lock(host_->mutex);
        return host_->sessions.size() > host_->options.limits.maxClients;
    }

    std::shared_ptr<detail::JobCore> find(std::uint64_t wire) {
        std::lock_guard lock(mutex_);
        auto it = jobs_.find(wire);
        return it == jobs_.end() ? nullptr : it->second;
    }

    void onCall(const net::Frame &frame) {
        const std::uint64_t wire = frame.job;
        auto call = net::readMeta<net::CallMeta>(frame);
        if (!call) {
            sendError(wire, Error{ErrorCode::invalidArgument, "invalid CALL"});
            return;
        }
        const CapabilityBinding *binding = host_->binding(call->capability);
        if (!binding) {
            sendError(wire, Error{ErrorCode::notFound, "capability " + call->capability + " is not exposed by this host"});
            return;
        }
        if (binding->version.major != call->major) {
            sendError(wire, Error{ErrorCode::versionMismatch,
                                  call->capability + " is version " + std::to_string(binding->version.major) +
                                      " on this host, the client asked for " + std::to_string(call->major)});
            return;
        }
        {
            std::lock_guard lock(mutex_);
            if (jobs_.count(wire)) {
                sendError(wire, Error{ErrorCode::invalidArgument, "job id already in use"});
                return;
            }
            if (jobs_.size() >= host_->options.limits.maxJobsPerClient) {
                sendError(wire, Error{ErrorCode::resourceExhausted, "too many jobs for this client"});
                return;
            }
        }
        for (const auto &digest : call->resources) {
            if (!host_->cache->has(digest)) {
                sendError(wire, Error{ErrorCode::invalidArgument, "resource " + digest + " was not uploaded"});
                return;
            }
        }
        std::any request;
        {
            CacheResolve resolve(*host_->cache);
            detail::ScopedResourceContext scope(&resolve);
            auto decoded = binding->decodeRequest(frame.payload);
            if (!decoded) {
                sendError(wire, decoded.error());
                return;
            }
            request = std::move(decoded).value();
        }
        auto job = std::make_shared<detail::JobCore>(wire, *binding, std::move(request), StartOptions{},
                                                     host_->jobEvents,
                                                     host_->rt.workDirectory() / "host" / ("session-" + std::to_string(id_)));
        std::weak_ptr<Session> weak = shared_from_this();
        job->setChunkCallback([weak, wire, binding](const std::any &chunk) {
            auto self = weak.lock();
            if (!self || !binding->encodeChunk)
                return;
            CollectProduced produced(*self->host_->cache, {});
            detail::ScopedResourceContext scope(&produced);
            auto bytes = binding->encodeChunk(chunk);
            if (!bytes)
                return;
            if (produced.produced.empty())
                self->send(net::Frame{net::MessageType::chunk, 0, wire, {}, std::move(bytes).value()});
            else
                self->send(net::makeFrame(net::MessageType::chunk, wire, net::ChunkMeta{produced.produced},
                                          std::move(bytes).value()));
        });
        job->setProgressCallback([weak, wire](const Progress &p) {
            if (auto self = weak.lock())
                self->send(net::makeFrame(net::MessageType::progress, wire,
                                          net::ProgressMeta{p.fraction, p.stage, p.message}));
        });
        job->setDoneCallback([weak, wire, binding](const detail::JobCore &core) {
            auto self = weak.lock();
            if (!self)
                return;
            {
                std::lock_guard lock(self->mutex_);
                self->jobs_.erase(wire);
            }
            if (auto error = core.error()) {
                self->sendError(wire, *error);
                return;
            }
            auto result = core.result();
            CollectProduced produced(*self->host_->cache, {});
            Result<Bytes> bytes = Error{ErrorCode::internal, "no result"};
            if (result) {
                detail::ScopedResourceContext scope(&produced);
                bytes = binding->encodeResult(*result);
            }
            if (!bytes) {
                self->sendError(wire, bytes.error());
                return;
            }
            self->send(net::makeFrame(net::MessageType::result, wire, net::ResultMeta{produced.produced},
                                      std::move(bytes).value()));
        });
        {
            std::lock_guard lock(mutex_);
            jobs_[wire] = job;
        }
        send(net::makeFrame(net::MessageType::accepted, wire, net::AcceptedMeta{}));
        host_->rt.local().start(job);
    }

    void onInput(const net::Frame &frame) {
        auto job = find(frame.job);
        if (!job || !job->binding().decodeInput)
            return;
        CacheResolve resolve(*host_->cache);
        detail::ScopedResourceContext scope(&resolve);
        auto input = job->binding().decodeInput(frame.payload);
        if (input)
            job->pushInput(std::move(input).value());
    }

    void onBlobHave(const net::Frame &frame) {
        auto meta = net::readMeta<net::BlobListMeta>(frame);
        net::BlobListMeta present;
        if (meta)
            for (auto &d : meta->digests)
                if (host_->cache->has(d))
                    present.digests.push_back(d);
        send(net::makeFrame(net::MessageType::blobHaveReply, frame.job, present));
    }

    void stored(std::uint64_t wire, const std::string &digest, bool ok, const std::string &message = {}) {
        send(net::makeFrame(net::MessageType::blobStored, wire, net::BlobStoredMeta{digest, ok, message}));
    }

    void onBlobPut(const net::Frame &frame) {
        auto meta = net::readMeta<net::BlobChunkMeta>(frame);
        if (!meta || !validDigest(meta->digest)) {
            sendError(frame.job, Error{ErrorCode::invalidArgument, "invalid BLOB_PUT"});
            return;
        }
        if (meta->total > host_->options.limits.maxResourceBytes) {
            stored(frame.job, meta->digest, false, "resource larger than the host limit");
            return;
        }
        auto &up = uploads_[meta->digest];
        if (meta->offset == 0) {
            up = Upload{};
            up.total = meta->total;
            up.path = host_->cache->stagingPath(meta->digest, id_);
            up.file = std::make_unique<std::ofstream>(up.path, std::ios::binary | std::ios::trunc);
        }
        if (!up.file || meta->offset != up.received || meta->total != up.total ||
            up.received + frame.payload.size() > up.total) {
            uploads_.erase(meta->digest);
            stored(frame.job, meta->digest, false, "out of order or oversized upload");
            return;
        }
        up.file->write(frame.payload.data(), static_cast<std::streamsize>(frame.payload.size()));
        up.received += frame.payload.size();
        if (up.received < up.total)
            return;
        up.file.reset();
        const auto staging = up.path;
        uploads_.erase(meta->digest);
        auto digest = sha256DigestOfFile(staging);
        std::error_code ec;
        if (!digest || *digest != meta->digest) {
            std::filesystem::remove(staging, ec);
            stored(frame.job, meta->digest, false, "content does not match its digest");
            return;
        }
        const auto final = host_->cache->finalPath(meta->digest);
        std::filesystem::rename(staging, final, ec);
        if (ec) {
            std::filesystem::remove(staging, ec);
            stored(frame.job, meta->digest, false, "cannot store the resource");
            return;
        }
        host_->cache->add(meta->digest, final, meta->total, true);
        stored(frame.job, meta->digest, true);
    }

    void onBlobGet(const net::Frame &frame) {
        auto meta = net::readMeta<net::BlobGetMeta>(frame);
        if (!meta) {
            sendError(frame.job, Error{ErrorCode::invalidArgument, "invalid BLOB_GET"});
            return;
        }
        const auto path = host_->cache->path(meta->digest);
        auto resource = path.empty() ? Result<Resource>(Error{ErrorCode::notFound, "unknown resource"})
                                     : Resource::fromFile(path);
        if (!resource) {
            sendError(frame.job, Error{ErrorCode::notFound, "resource " + meta->digest + " is no longer available"});
            return;
        }
        streamBlob(frame.job, meta->digest, std::move(resource).value(), 0, connGen_.load());
    }

    void streamBlob(std::uint64_t wire, std::string digest, Resource resource, std::uint64_t offset,
                    std::uint64_t gen) {
        if (gen != connGen_.load())
            return; // the connection changed: the client asks again after resuming
        const std::uint64_t total = resource.size();
        Bytes chunk(static_cast<std::size_t>(std::min<std::uint64_t>(net::blobChunkBytes, total - offset)));
        auto read = resource.read(offset, chunk);
        if (!read) {
            sendError(wire, read.error());
            return;
        }
        chunk.resize(*read);
        const std::uint64_t next = offset + chunk.size();
        std::weak_ptr<Session> weak = shared_from_this();
        send(net::makeFrame(net::MessageType::blobData, wire, net::BlobChunkMeta{digest, offset, total}, std::move(chunk)),
             net::Priority::bulk, [weak, wire, digest, resource, next, total, gen] {
                 if (next >= total)
                     return;
                 if (auto self = weak.lock())
                     self->streamBlob(wire, digest, resource, next, gen);
             });
    }

    void onClosed(const Error &error) {
        if (handedOver_)
            return;
        bool keep;
        {
            std::lock_guard lock(connMutex_);
            attached_ = false;
            keep = ready_ && !bye_ && !closing_ && resumable_ && host_->options.resumeGraceMs > 0 && host_->running();
        }
        if (!keep) {
            finalClose(error);
            return;
        }
        host_->publish(ConnectionState::disconnected, {},
                       name() + " lost its connection (" + error.message + "), session kept " +
                           std::to_string(host_->options.resumeGraceMs / 1000) + " s for a resume");
        std::weak_ptr<Session> weak = shared_from_this();
        graceTimer_ = host_->io->schedule(std::chrono::milliseconds(host_->options.resumeGraceMs), [weak, error] {
            if (auto self = weak.lock(); self && !self->currentConnection())
                self->finalClose(Error{ErrorCode::timeout, "not resumed in time"});
        });
    }

    void finalClose(const Error &error) {
        if (finalClosed_.exchange(true))
            return;
        ackTimer_.reset();
        graceTimer_.reset();
        std::map<std::uint64_t, std::shared_ptr<detail::JobCore>> jobs;
        {
            std::lock_guard lock(mutex_);
            jobs.swap(jobs_);
        }
        for (auto &[wire, job] : jobs)
            job->cancel();
        for (auto &[digest, up] : uploads_) {
            up.file.reset();
            std::error_code ec;
            std::filesystem::remove(up.path, ec);
        }
        uploads_.clear();
        if (ready_)
            host_->publish(ConnectionState::disconnected, {},
                           name() + (bye_ ? " disconnected" : " disconnected: " + error.message));
        const bool reverse = !host_->options.connectTo.empty() && via_.rfind("reverse", 0) == 0;
        auto host = host_;
        host->removeSession(shared_from_this());
        if (reverse)
            host->scheduleReverse();
    }

    static constexpr std::uint64_t maxResumeBuffer = 64ull * 1024 * 1024;

    std::shared_ptr<Host::Impl> host_;
    mutable std::mutex connMutex_;
    std::shared_ptr<net::Connection> conn_;
    bool attached_ = false;
    std::atomic<std::uint64_t> connGen_{0};
    const std::uint64_t id_;
    const std::string via_;
    std::atomic<bool> ready_{false};
    std::atomic<bool> closing_{false};
    std::atomic<bool> finalClosed_{false};
    bool bye_ = false;
    bool handedOver_ = false;
    std::string sessionId_, resumeKey_;
    // replay (docs/DESIGN.md, section 10.6)
    std::uint64_t outCount_ = 0;
    std::deque<std::pair<std::uint64_t, Bytes>> buffer_;
    std::uint64_t bufferBytes_ = 0;
    bool resumable_ = true;
    std::uint64_t inCount_ = 0;     // network thread only
    std::uint64_t lastAckSent_ = 0; // network thread only
    std::shared_ptr<void> handshakeTimer_, graceTimer_, ackTimer_;
    std::mutex mutex_;
    std::map<std::uint64_t, std::shared_ptr<detail::JobCore>> jobs_;
    std::map<std::string, Upload> uploads_; // network thread only
};

std::shared_ptr<Host::Impl::Session> Host::Impl::findSession(const std::string &id) {
    std::lock_guard lock(mutex);
    for (auto &s : sessions)
        if (s->sessionId() == id)
            return s;
    return nullptr;
}

void Host::Impl::addSession(std::shared_ptr<net::Connection> conn, std::string via) {
    std::shared_ptr<Session> session;
    {
        std::lock_guard lock(mutex);
        if (stopping) {
            conn->close("host stopping");
            return;
        }
        session = std::make_shared<Session>(shared_from_this(), std::move(conn), nextSession++, std::move(via));
        sessions.insert(session);
    }
    session->begin();
}

// ---------------------------------------------------------------------------------------
// Host
// ---------------------------------------------------------------------------------------

Host::Host(Runtime &runtime, HostOptions options) : impl_(std::make_shared<Impl>(runtime, std::move(options))) {}

Host::~Host() {
    stop();
}

Result<void> Host::start() {
    auto &impl = *impl_;
    auto &o = impl.options;
    {
        std::lock_guard lock(impl.mutex);
        if (impl.started)
            return Error{ErrorCode::internal, "host already started"};
    }
    if (!o.listenEnabled && o.connectTo.empty() && o.relay.empty())
        return Error{ErrorCode::invalidArgument, "the host has nowhere to be reached: enable listen, connectTo or relay"};

    // Capabilities to expose.
    std::map<std::string, const CapabilityBinding *> exposed;
    for (const auto *b : impl.rt.local().exposable())
        exposed[b->name] = b;
    if (!o.expose.empty()) {
        std::map<std::string, const CapabilityBinding *> chosen;
        for (const auto &name : o.expose) {
            auto it = exposed.find(name);
            if (it == exposed.end())
                return Error{ErrorCode::notFound, "cannot expose " + name +
                                                      ": no local implementation (or it is local-only)"};
            chosen.insert(*it);
        }
        exposed.swap(chosen);
    }
    if (exposed.empty())
        impl.rt.log(LogLevel::warning, "host: no capability to expose (register them with Runtime::provide)");

    std::string token = o.token;
    if (!o.requireToken) {
        auto hp = net::parseHostPort(o.listen, 7777);
        if (!o.relay.empty() || !o.connectTo.empty() || !hp || !net::isLoopback(hp->first))
            return Error{ErrorCode::permissionDenied, "a host without token may only listen on a loopback address"};
    } else if (token.empty()) {
        token = net::randomSecret(24);
    }
    std::string room = o.room;
    if (!o.relay.empty() && room.empty())
        room = net::randomSecret(18);

    impl.io = std::make_unique<net::IoThread>();
    impl.cache = std::make_unique<BlobCache>(impl.rt.workDirectory() / "host-cache", o.limits.maxCacheBytes);
    {
        std::lock_guard lock(impl.mutex);
        impl.token = token;
        impl.room = room;
        impl.exposed = std::move(exposed);
        impl.started = true;
        impl.stopping = false;
    }

    auto self = impl_;
    if (o.listenEnabled) {
        auto hp = net::parseHostPort(o.listen, 7777);
        if (!hp)
            return hp.error();
        net::ServerTls tls;
        tls.enabled = o.tls;
        if (!o.tls && !net::isLoopback(hp->first) && !o.insecure)
            return Error{ErrorCode::permissionDenied,
                         "refusing to listen without TLS on " + o.listen +
                             ": use TLS, a loopback address (behind a tunnel) or --insecure on a trusted network"};
        std::string fingerprint;
        if (o.tls) {
            if (o.certFile.empty()) {
                const auto dir = o.certDirectory.empty() ? defaultCertificateDirectory(impl.rt.options().appId)
                                                         : o.certDirectory;
                auto files = net::ensureSelfSignedCertificate(dir, impl.rt.options().appId);
                if (!files)
                    return files.error();
                tls.certFile = files->certFile;
                tls.keyFile = files->keyFile;
                fingerprint = files->fingerprint;
            } else {
                tls.certFile = o.certFile;
                tls.keyFile = o.keyFile;
                auto fp = net::certificateFingerprint(o.certFile);
                if (!fp)
                    return fp.error();
                fingerprint = *fp;
            }
        }
        std::weak_ptr<Impl> weak = self;
        auto listener = net::Listener::listen(
            *impl.io, hp->first, hp->second, tls,
            [weak](std::shared_ptr<net::Connection> conn) {
                if (auto s = weak.lock())
                    s->addSession(std::move(conn), "listener");
            },
            o.limits.maxFrameBytes + net::frameHeaderSize);
        if (!listener)
            return listener.error();
        {
            std::lock_guard lock(impl.mutex);
            impl.listener = *listener;
            impl.fingerprint = fingerprint;
        }
        impl.publish(ConnectionState::listening, (*listener)->address(),
                     o.tls ? "TLS, certificate " + fingerprint : "no TLS");
    }

    net::ConnectOptions co;
    co.tls.fingerprint = o.fingerprint;
    co.tls.caFile = o.caFile;
    co.tls.insecureSkipVerify = o.insecureSkipVerify;

    if (!o.relay.empty()) {
        auto url = net::parseUrl(o.relay);
        if (!url)
            return url.error();
        std::weak_ptr<Impl> weak = self;
        const std::string endpoint = "relay " + o.relay;
        impl.relay = net::RelayRegistration::start(
            *impl.io, *url, room, o.relayKey, co,
            [weak](std::shared_ptr<net::Connection> conn) {
                auto s = weak.lock();
                if (!s)
                    return;
                if (!s->options.endToEnd) {
                    s->addSession(std::move(conn), "relay");
                    return;
                }
                net::secureServer(*s->io, std::move(conn), s->token, [weak](Result<std::shared_ptr<net::Connection>> r) {
                    auto host = weak.lock();
                    if (!host)
                        return;
                    if (!r) {
                        host->rt.log(LogLevel::warning, "host: relayed client refused: " + r.error().message);
                        return;
                    }
                    host->addSession(*r, "relay (end-to-end encrypted)");
                });
            },
            [weak, endpoint](ConnectionState state, std::optional<Error> error) {
                if (auto s = weak.lock())
                    s->publish(state, endpoint, state == ConnectionState::listening ? "registered on the relay" : "",
                               std::move(error));
            });
    }

    if (!o.connectTo.empty()) {
        auto url = net::parseUrl(o.connectTo);
        if (!url)
            return url.error();
        impl.io->post([self] { self->connectReverse(); });
    }
    return {};
}

void Host::stop() {
    auto &impl = *impl_;
    std::set<std::shared_ptr<Impl::Session>> sessions;
    std::shared_ptr<net::Listener> listener;
    std::shared_ptr<net::RelayRegistration> relay;
    {
        std::lock_guard lock(impl.mutex);
        if (!impl.started || impl.stopping)
            return;
        impl.stopping = true;
        sessions = impl.sessions;
        listener = std::move(impl.listener);
        relay = std::move(impl.relay);
        impl.reverseRetry.reset();
    }
    if (listener)
        listener->close();
    if (relay)
        relay->stop();
    for (auto &s : sessions)
        s->close("host stopping");
    impl.stopCv.notify_all();
    // Give the network thread a moment to send the close frames.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    if (impl.io)
        impl.io->stop();
    {
        std::lock_guard lock(impl.mutex);
        impl.sessions.clear();
        impl.started = false;
    }
}

int Host::run(const std::atomic<bool> *stopFlag) {
    while (running() && !(stopFlag && stopFlag->load()))
        impl_->rt.pollFor(std::chrono::milliseconds(100));
    stop();
    impl_->rt.poll();
    return 0;
}

bool Host::running() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->started && !impl_->stopping;
}

const std::string &Host::token() const {
    return impl_->token;
}
const std::string &Host::room() const {
    return impl_->room;
}
std::string Host::fingerprint() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->fingerprint;
}
std::uint16_t Host::port() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->listener ? impl_->listener->port() : 0;
}
std::vector<std::string> Host::exposed() const {
    std::lock_guard lock(impl_->mutex);
    std::vector<std::string> out;
    for (auto &[name, b] : impl_->exposed)
        out.push_back(name);
    return out;
}
std::size_t Host::clients() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->sessions.size();
}

std::vector<std::string> Host::describe() const {
    std::lock_guard lock(impl_->mutex);
    const auto &o = impl_->options;
    std::vector<std::string> lines;
    if (impl_->listener) {
        lines.push_back("listening on " + impl_->listener->address() +
                        (impl_->listener->secure() ? " (TLS)" : " (no TLS)"));
        if (!impl_->fingerprint.empty())
            lines.push_back("certificate fingerprint: " + impl_->fingerprint);
    }
    if (!o.relay.empty())
        lines.push_back("relay: " + o.relay + "  room: " + impl_->room);
    if (!o.connectTo.empty())
        lines.push_back("reverse connection to: " + o.connectTo);
    if (o.requireToken)
        lines.push_back("access token: " + impl_->token);
    std::string caps;
    for (auto &[name, b] : impl_->exposed)
        caps += (caps.empty() ? "" : ", ") + name;
    lines.push_back("exposed capabilities: " + (caps.empty() ? std::string("none") : caps));
    return lines;
}

} // namespace cyeip::host
