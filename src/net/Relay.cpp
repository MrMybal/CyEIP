// Relay pairing (docs/DESIGN.md, section 11.3): the client join, the host
// registration and the relay server that forwards messages between them.

#include <cyeip/Net.h>

#include <algorithm>
#include <map>
#include <mutex>

namespace cyeip::net {

namespace {

std::string shortRoom(const std::string &room) {
    return room.size() > 6 ? room.substr(0, 6) + "..." : room;
}

Frame relayError(ErrorCode code, const std::string &message) {
    return makeFrame(MessageType::relayError, 0, ErrorMeta{std::string(cyeip::toString(code)), message});
}

} // namespace

// ---------------------------------------------------------------------------------------
// Client join
// ---------------------------------------------------------------------------------------

void joinRelay(IoThread &io, const Url &relay, const std::string &room, const ConnectOptions &options,
               ConnectHandler done, std::chrono::milliseconds pairTimeout) {
    struct State {
        ConnectHandler done;
        std::shared_ptr<void> timer;
        std::mutex mutex;
        bool finished = false;
        void finish(Result<std::shared_ptr<Connection>> r) {
            ConnectHandler cb;
            {
                std::lock_guard lock(mutex);
                if (finished)
                    return;
                finished = true;
                cb = std::move(done);
                timer.reset();
            }
            cb(std::move(r));
        }
    };
    auto state = std::make_shared<State>();
    state->done = std::move(done);
    IoThread *ioPtr = &io;
    connect(io, relay, options, [state, room, pairTimeout, ioPtr](Result<std::shared_ptr<Connection>> r) {
        if (!r) {
            state->finish(r.error());
            return;
        }
        auto conn = *r;
        conn->start(
            [state, conn](Bytes &&message) {
                auto frame = decodeFrame(message);
                if (!frame) {
                    conn->close("invalid relay message");
                    state->finish(Error{ErrorCode::invalidArgument, "invalid message from the relay"});
                    return;
                }
                if (frame->type == MessageType::relayPaired) {
                    state->finish(conn);
                } else if (frame->type == MessageType::relayError) {
                    auto meta = readMeta<ErrorMeta>(*frame);
                    conn->close("relay error");
                    state->finish(meta ? toError(*meta) : Error{ErrorCode::unavailable, "relay error"});
                }
            },
            [state](const Error &error) {
                state->finish(Error{ErrorCode::unavailable, "relay closed the connection: " + error.message});
            });
        conn->sendFrame(makeFrame(MessageType::relayJoin, 0, RelayJoinMeta{room}), Priority::control);
        auto timer = ioPtr->schedule(pairTimeout, [state, conn] {
            conn->close("pairing timeout");
            state->finish(Error{ErrorCode::timeout, "the relay did not pair this client with a host in time "
                                                    "(is the host running and registered in this room?)"});
        });
        std::lock_guard lock(state->mutex);
        if (!state->finished)
            state->timer = std::move(timer);
    });
}

// ---------------------------------------------------------------------------------------
// Host registration
// ---------------------------------------------------------------------------------------

namespace {

class Registration final : public RelayRegistration, public std::enable_shared_from_this<Registration> {
public:
    Registration(IoThread &io, Url relay, std::string room, std::string key, ConnectOptions options,
                 ClientHandler onClient, StateHandler onState)
        : io_(io), relay_(std::move(relay)), room_(std::move(room)), key_(std::move(key)), options_(std::move(options)),
          onClient_(std::move(onClient)), onState_(std::move(onState)) {}

    void begin() { attempt(); }

    void stop() override {
        std::shared_ptr<Connection> control;
        {
            std::lock_guard lock(mutex_);
            stopped_ = true;
            control = std::move(control_);
            retry_.reset();
        }
        if (control)
            control->close("host stopped");
    }

private:
    void attempt() {
        {
            std::lock_guard lock(mutex_);
            if (stopped_)
                return;
        }
        onState_(ConnectionState::connecting, std::nullopt);
        auto self = shared_from_this();
        connect(io_, relay_, options_, [self](Result<std::shared_ptr<Connection>> r) {
            if (!r) {
                self->retryLater(r.error());
                return;
            }
            self->onControl(*r);
        });
    }

    void onControl(std::shared_ptr<Connection> conn) {
        {
            std::lock_guard lock(mutex_);
            if (stopped_) {
                conn->close("host stopped");
                return;
            }
            control_ = conn;
        }
        auto self = shared_from_this();
        std::weak_ptr<Connection> weak = conn;
        conn->start(
            [self, weak](Bytes &&message) {
                auto frame = decodeFrame(message);
                if (!frame)
                    return;
                switch (frame->type) {
                case MessageType::relayReady:
                    self->delay_ = std::chrono::milliseconds(1000);
                    self->onState_(ConnectionState::listening, std::nullopt);
                    break;
                case MessageType::relayIncoming:
                    if (auto meta = readMeta<RelayIncomingMeta>(*frame))
                        self->openData(meta->session);
                    break;
                case MessageType::relayError: {
                    auto meta = readMeta<ErrorMeta>(*frame);
                    Error error = meta ? toError(*meta) : Error{ErrorCode::unavailable, "relay error"};
                    if (error.code == ErrorCode::unauthenticated || error.code == ErrorCode::permissionDenied) {
                        {
                            std::lock_guard lock(self->mutex_);
                            self->stopped_ = true;
                        }
                        self->onState_(ConnectionState::failed, error);
                    } else {
                        self->lastError_ = error;
                    }
                    if (auto c = weak.lock())
                        c->close("relay error");
                    break;
                }
                default:
                    break;
                }
            },
            [self](const Error &error) {
                {
                    std::lock_guard lock(self->mutex_);
                    self->control_.reset();
                }
                self->retryLater(self->lastError_ ? *self->lastError_ : error);
                self->lastError_.reset();
            });
        conn->sendFrame(makeFrame(MessageType::relayHost, 0, RelayHostMeta{room_, key_}), Priority::control);
    }

    void openData(const std::string &session) {
        auto self = shared_from_this();
        connect(io_, relay_, options_, [self, session](Result<std::shared_ptr<Connection>> r) {
            if (!r)
                return;
            auto conn = *r;
            conn->start(
                [self, conn](Bytes &&message) {
                    auto frame = decodeFrame(message);
                    if (frame && frame->type == MessageType::relayPaired)
                        self->onClient_(conn);
                    else
                        conn->close("unexpected relay message");
                },
                [](const Error &) {});
            conn->sendFrame(makeFrame(MessageType::relayAccept, 0, RelayAcceptMeta{self->room_, session, self->key_}),
                            Priority::control);
        });
    }

    void retryLater(const Error &error) {
        std::lock_guard lock(mutex_);
        if (stopped_)
            return;
        onState_(ConnectionState::reconnecting, error);
        auto self = shared_from_this();
        retry_ = io_.schedule(delay_, [self] { self->attempt(); });
        delay_ = std::min(delay_ * 2, std::chrono::milliseconds(30000));
    }

    IoThread &io_;
    Url relay_;
    std::string room_, key_;
    ConnectOptions options_;
    ClientHandler onClient_;
    StateHandler onState_;
    std::mutex mutex_;
    bool stopped_ = false;
    std::shared_ptr<Connection> control_;
    std::shared_ptr<void> retry_;
    std::chrono::milliseconds delay_{1000};
    std::optional<Error> lastError_;
};

} // namespace

std::shared_ptr<RelayRegistration> RelayRegistration::start(IoThread &io, const Url &relay, const std::string &room,
                                                            const std::string &key, const ConnectOptions &options,
                                                            ClientHandler onClient, StateHandler onState) {
    auto r = std::make_shared<Registration>(io, relay, room, key, options, std::move(onClient), std::move(onState));
    r->begin();
    return r;
}

// ---------------------------------------------------------------------------------------
// Relay server
// ---------------------------------------------------------------------------------------

namespace {

class RelayServerImpl final : public RelayServer, public std::enable_shared_from_this<RelayServerImpl> {
public:
    RelayServerImpl(IoThread &io, RelayServerOptions options, Log log)
        : io_(io), options_(std::move(options)), log_(std::move(log)) {}

    Result<void> open() {
        auto hp = parseHostPort(options_.listen, 8443);
        if (!hp)
            return hp.error();
        std::weak_ptr<RelayServerImpl> weak = shared_from_this();
        auto listener = Listener::listen(
            io_, hp->first, hp->second, options_.tls,
            [weak](std::shared_ptr<Connection> conn) {
                if (auto self = weak.lock())
                    self->onConnection(std::move(conn));
            },
            options_.maxMessageBytes);
        if (!listener)
            return listener.error();
        listener_ = *listener;
        return {};
    }

    std::uint16_t port() const override { return listener_ ? listener_->port() : 0; }
    std::string address() const override { return listener_ ? listener_->address() : std::string(); }
    std::size_t rooms() const override {
        std::lock_guard lock(mutex_);
        return rooms_.size();
    }
    std::size_t sessions() const override {
        std::lock_guard lock(mutex_);
        std::size_t n = 0;
        for (const auto &[id, room] : rooms_)
            n += room.sessions;
        return n;
    }
    void stop() override {
        if (listener_)
            listener_->close();
        std::map<std::string, Room> rooms;
        std::map<std::string, Pending> pending;
        {
            std::lock_guard lock(mutex_);
            rooms.swap(rooms_);
            pending.swap(pending_);
        }
        for (auto &[id, room] : rooms)
            room.control->close("relay stopped");
        for (auto &[id, p] : pending)
            p.client->close("relay stopped");
    }

private:
    struct Room {
        std::shared_ptr<Connection> control;
        std::uint32_t sessions = 0;
    };
    struct Pending {
        std::shared_ptr<Connection> client;
        std::string room;
        std::shared_ptr<void> timer;
    };

    void log(const std::string &text) {
        if (log_)
            log_(text);
    }

    void onConnection(std::shared_ptr<Connection> conn) {
        auto self = shared_from_this();
        // Every connection must introduce itself quickly.
        auto timer = std::make_shared<std::shared_ptr<void>>(
            io_.schedule(std::chrono::milliseconds(15000), [conn] { conn->close("no relay handshake"); }));
        conn->start(
            [self, conn, timer](Bytes &&message) {
                timer->reset();
                self->onFirstMessage(conn, std::move(message));
            },
            [](const Error &) {});
    }

    void onFirstMessage(const std::shared_ptr<Connection> &conn, Bytes &&message) {
        auto frame = decodeFrame(message, options_.maxMessageBytes);
        if (!frame) {
            conn->close("invalid frame");
            return;
        }
        switch (frame->type) {
        case MessageType::relayHost: {
            auto meta = readMeta<RelayHostMeta>(*frame);
            if (meta)
                registerHost(conn, *meta);
            else
                conn->close("invalid RELAY_HOST");
            break;
        }
        case MessageType::relayJoin: {
            auto meta = readMeta<RelayJoinMeta>(*frame);
            if (meta)
                join(conn, *meta);
            else
                conn->close("invalid RELAY_JOIN");
            break;
        }
        case MessageType::relayAccept: {
            auto meta = readMeta<RelayAcceptMeta>(*frame);
            if (meta)
                accept(conn, *meta);
            else
                conn->close("invalid RELAY_ACCEPT");
            break;
        }
        default:
            conn->close("expected a relay handshake");
        }
    }

    bool keyOk(const std::string &key) const {
        return options_.key.empty() || constantTimeEquals(options_.key, key);
    }

    void reject(const std::shared_ptr<Connection> &conn, ErrorCode code, const std::string &message) {
        conn->sendFrame(relayError(code, message), Priority::control);
        conn->close(message);
    }

    void registerHost(const std::shared_ptr<Connection> &conn, const RelayHostMeta &meta) {
        if (!keyOk(meta.key)) {
            log("refused a host with a wrong relay key from " + conn->remoteAddress());
            reject(conn, ErrorCode::unauthenticated, "wrong relay key");
            return;
        }
        if (meta.room.size() < 16) {
            reject(conn, ErrorCode::invalidArgument, "room identifiers need at least 16 characters");
            return;
        }
        {
            std::lock_guard lock(mutex_);
            auto it = rooms_.find(meta.room);
            if (it != rooms_.end() && it->second.control->isOpen()) {
                reject(conn, ErrorCode::permissionDenied, "room already in use");
                return;
            }
            if (rooms_.size() >= options_.maxRooms && it == rooms_.end()) {
                reject(conn, ErrorCode::resourceExhausted, "relay is full");
                return;
            }
            rooms_[meta.room] = Room{conn, 0};
        }
        log("host registered room " + shortRoom(meta.room) + " from " + conn->remoteAddress());
        auto self = shared_from_this();
        const std::string room = meta.room;
        conn->start([](Bytes &&) {},
                    [self, room, conn](const Error &) {
                        std::vector<std::shared_ptr<Connection>> waiting;
                        {
                            std::lock_guard lock(self->mutex_);
                            auto it = self->rooms_.find(room);
                            if (it != self->rooms_.end() && it->second.control == conn)
                                self->rooms_.erase(it);
                            for (auto p = self->pending_.begin(); p != self->pending_.end();) {
                                if (p->second.room == room) {
                                    waiting.push_back(p->second.client);
                                    p = self->pending_.erase(p);
                                } else {
                                    ++p;
                                }
                            }
                        }
                        for (auto &c : waiting)
                            c->close("host left");
                        self->log("host left room " + shortRoom(room));
                    });
        conn->sendFrame(Frame{MessageType::relayReady, 0, 0, {}, {}}, Priority::control);
    }

    void join(const std::shared_ptr<Connection> &client, const RelayJoinMeta &meta) {
        std::shared_ptr<Connection> control;
        const std::string session = randomSecret(12);
        {
            std::lock_guard lock(mutex_);
            auto it = rooms_.find(meta.room);
            if (it == rooms_.end()) {
                client->sendFrame(relayError(ErrorCode::unavailable, "no host is registered in this room"),
                                  Priority::control);
                client->close("unknown room");
                return;
            }
            if (it->second.sessions >= options_.maxSessionsPerRoom) {
                client->sendFrame(relayError(ErrorCode::resourceExhausted, "too many clients in this room"),
                                  Priority::control);
                client->close("room full");
                return;
            }
            control = it->second.control;
            auto self = shared_from_this();
            auto timer = io_.schedule(std::chrono::milliseconds(options_.pairTimeoutMs), [self, session] {
                std::shared_ptr<Connection> c;
                {
                    std::lock_guard lock2(self->mutex_);
                    auto p = self->pending_.find(session);
                    if (p == self->pending_.end())
                        return;
                    c = p->second.client;
                    self->pending_.erase(p);
                }
                c->sendFrame(relayError(ErrorCode::timeout, "the host did not accept in time"), Priority::control);
                c->close("pairing timeout");
            });
            pending_[session] = Pending{client, meta.room, std::move(timer)};
        }
        // A client sends nothing before RELAY_PAIRED; closing it cancels the pairing.
        auto self = shared_from_this();
        client->start([client](Bytes &&) { client->close("message before pairing"); },
                      [self, session](const Error &) {
                          std::lock_guard lock(self->mutex_);
                          self->pending_.erase(session);
                      });
        control->sendFrame(makeFrame(MessageType::relayIncoming, 0, RelayIncomingMeta{session}), Priority::control);
    }

    void accept(const std::shared_ptr<Connection> &hostConn, const RelayAcceptMeta &meta) {
        if (!keyOk(meta.key)) {
            reject(hostConn, ErrorCode::unauthenticated, "wrong relay key");
            return;
        }
        std::shared_ptr<Connection> client;
        {
            std::lock_guard lock(mutex_);
            auto p = pending_.find(meta.session);
            if (p == pending_.end() || p->second.room != meta.room) {
                reject(hostConn, ErrorCode::notFound, "unknown or expired session");
                return;
            }
            client = p->second.client;
            pending_.erase(p);
            auto room = rooms_.find(meta.room);
            if (room != rooms_.end())
                ++room->second.sessions;
        }
        auto self = shared_from_this();
        const std::string room = meta.room;
        auto ended = std::make_shared<std::once_flag>();
        auto onEnd = [self, room, ended] {
            std::call_once(*ended, [&] {
                std::lock_guard lock(self->mutex_);
                auto it = self->rooms_.find(room);
                if (it != self->rooms_.end() && it->second.sessions > 0)
                    --it->second.sessions;
            });
        };
        std::weak_ptr<Connection> weakClient = client, weakHost = hostConn;
        client->start(
            [weakHost](Bytes &&m) {
                if (auto h = weakHost.lock())
                    h->send(std::move(m), Priority::job);
            },
            [weakHost, onEnd](const Error &) {
                if (auto h = weakHost.lock())
                    h->close("client left");
                onEnd();
            });
        hostConn->start(
            [weakClient](Bytes &&m) {
                if (auto c = weakClient.lock())
                    c->send(std::move(m), Priority::job);
            },
            [weakClient, onEnd](const Error &) {
                if (auto c = weakClient.lock())
                    c->close("host left");
                onEnd();
            });
        // Keep both ends alive while they forward to each other.
        auto pair = std::make_shared<std::pair<std::shared_ptr<Connection>, std::shared_ptr<Connection>>>(client,
                                                                                                          hostConn);
        {
            std::lock_guard lock(mutex_);
            pairs_.push_back(pair);
            pairs_.erase(std::remove_if(pairs_.begin(), pairs_.end(),
                                        [](auto &p) { return !p->first->isOpen() && !p->second->isOpen(); }),
                         pairs_.end());
        }
        const Frame paired{MessageType::relayPaired, 0, 0, {}, {}};
        client->sendFrame(paired, Priority::control);
        hostConn->sendFrame(paired, Priority::control);
        log("paired a client from " + client->remoteAddress() + " in room " + shortRoom(room));
    }

    IoThread &io_;
    RelayServerOptions options_;
    Log log_;
    std::shared_ptr<Listener> listener_;
    mutable std::mutex mutex_;
    std::map<std::string, Room> rooms_;
    std::map<std::string, Pending> pending_;
    std::vector<std::shared_ptr<std::pair<std::shared_ptr<Connection>, std::shared_ptr<Connection>>>> pairs_;
};

} // namespace

Result<std::shared_ptr<RelayServer>> RelayServer::start(IoThread &io, const RelayServerOptions &options, Log log) {
    auto server = std::make_shared<RelayServerImpl>(io, options, std::move(log));
    auto opened = server->open();
    if (!opened)
        return opened.error();
    return std::shared_ptr<RelayServer>(server);
}

} // namespace cyeip::net
