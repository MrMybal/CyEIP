// WebSocket transport over Boost.Beast: plain or TLS, client or server side.

#include "Internal.h"

#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

namespace cyeip::net {

namespace beast = boost::beast;
namespace websocket = beast::websocket;
using tcp = boost::asio::ip::tcp;
namespace asio = boost::asio;
namespace ssl = boost::asio::ssl;

// ---------------------------------------------------------------------------------------
// IoThread
// ---------------------------------------------------------------------------------------

namespace {
// asio::io_context whose shutdown() (protected, normally run by its destructor) can be
// called once the thread has stopped.
class StoppableContext : public asio::io_context {
public:
    using asio::io_context::io_context;
    void destroyPendingHandlers() { shutdown(); }
};
} // namespace

struct IoThread::Impl {
    StoppableContext io{1};
    asio::executor_work_guard<asio::io_context::executor_type> guard{asio::make_work_guard(io)};
    std::thread thread;
    std::atomic<bool> stopped{false};
};

IoThread::IoThread() : impl_(std::make_shared<Impl>()) {
    // The thread owns the context too: if the last IoThread reference goes away on this
    // very thread (inside a handler), the context must outlive run().
    impl_->thread = std::thread([impl = impl_] {
        for (;;) {
            try {
                impl->io.run();
                return;
            } catch (...) {
                // A handler threw: keep the loop alive for the other connections.
            }
        }
    });
}

IoThread::~IoThread() {
    stop();
}

void IoThread::stop() {
    if (impl_->stopped.exchange(true))
        return;
    impl_->guard.reset();
    impl_->io.stop();
    if (impl_->thread.joinable()) {
        if (impl_->thread.get_id() == std::this_thread::get_id()) {
            // Called from a handler: run() returns once this handler does, and the thread
            // then releases the context (and its pending handlers) itself.
            impl_->thread.detach();
            return;
        }
        impl_->thread.join();
    }
    // Pending handlers (timers, posted work, socket operations) often hold, through their
    // captures, the very object that owns this IoThread: a cycle that would keep both alive
    // forever. Destroy them now, without running them, as the io_context destructor would.
    impl_->io.destroyPendingHandlers();
}

void IoThread::post(std::function<void()> fn) {
    if (impl_->stopped) // would never run, and could keep its captures alive
        return;
    asio::post(impl_->io, std::move(fn));
}

std::shared_ptr<void> IoThread::schedule(std::chrono::milliseconds delay, std::function<void()> fn) {
    if (impl_->stopped)
        return nullptr;
    auto timer = std::make_shared<asio::steady_timer>(impl_->io, delay);
    timer->async_wait([timer, fn = std::move(fn)](const boost::system::error_code &ec) {
        if (!ec)
            fn();
    });
    std::weak_ptr<asio::steady_timer> weak = timer;
    std::weak_ptr<Impl> context = impl_; // the handle may outlive the IoThread
    return std::shared_ptr<void>(nullptr, [weak, context](void *) {
        if (auto impl = context.lock(); impl && !impl->stopped)
            asio::post(impl->io, [weak] {
                if (auto t = weak.lock())
                    t->cancel();
            });
    });
}

void *IoThread::nativeContext() {
    return static_cast<asio::io_context *>(&impl_->io);
}

namespace detail {
asio::io_context &context(IoThread &io) {
    return *static_cast<asio::io_context *>(io.nativeContext());
}
} // namespace detail

// ---------------------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------------------

namespace {

using PlainWs = websocket::stream<beast::tcp_stream>;
using TlsWs = websocket::stream<beast::ssl_stream<beast::tcp_stream>>;

void setTimeouts(auto &ws, bool server) {
    websocket::stream_base::timeout t{};
    t.handshake_timeout = std::chrono::seconds(20);
    t.idle_timeout = std::chrono::seconds(60);
    t.keep_alive_pings = true;
    (void)server;
    ws.set_option(t);
}

template <class Ws> class WsConnection final : public Connection, public std::enable_shared_from_this<WsConnection<Ws>> {
public:
    WsConnection(Ws ws, std::string remote, bool secure, std::string fingerprint, std::size_t maxMessage)
        : ws_(std::move(ws)), remote_(std::move(remote)), secure_(secure), fingerprint_(std::move(fingerprint)) {
        ws_.binary(true);
        ws_.read_message_max(maxMessage);
        ws_.auto_fragment(false);
    }

    void start(MessageHandler onMessage, CloseHandler onClose) override {
        asio::dispatch(ws_.get_executor(), [self = this->shared_from_this(), onMessage = std::move(onMessage),
                                            onClose = std::move(onClose)]() mutable {
            // Calling start() again only replaces the handlers (relay pairing hands a connection over).
            self->onMessage_ = std::move(onMessage);
            self->onClose_ = std::move(onClose);
            if (!self->open_) {
                self->notifyClosed();
                return;
            }
            if (!self->reading_) {
                self->reading_ = true;
                self->doRead();
            }
        });
    }

    void send(Bytes message, Priority priority, std::function<void()> onWritten) override {
        asio::post(ws_.get_executor(), [self = this->shared_from_this(), message = std::move(message), priority,
                                        onWritten = std::move(onWritten)]() mutable {
            if (!self->open_ || self->closing_)
                return;
            self->queues_[static_cast<std::size_t>(priority)].push_back({std::move(message), std::move(onWritten)});
            if (!self->writing_)
                self->doWrite();
        });
    }

    void close(const std::string &reason) override {
        asio::post(ws_.get_executor(), [self = this->shared_from_this(), reason] {
            if (!self->open_ || self->closing_)
                return;
            self->closing_ = true;
            self->closeReason_ = reason.empty() ? "closed" : reason;
            if (!self->writing_)
                self->doClose();
        });
    }

    bool isOpen() const override { return open_.load(); }
    std::string remoteAddress() const override { return remote_; }
    bool secure() const override { return secure_; }
    std::string peerFingerprint() const override { return fingerprint_; }

private:
    struct Outgoing {
        Bytes data;
        std::function<void()> onWritten;
    };

    // Travels with the pending read. A read that never completes was destroyed by the
    // io_context shutting down: the handlers are then dropped, since they often hold this
    // connection or its owner, and that cycle would otherwise never be broken.
    struct ReadGuard {
        std::shared_ptr<WsConnection> self;
        bool completed = false;
        explicit ReadGuard(std::shared_ptr<WsConnection> s) : self(std::move(s)) {}
        ReadGuard(const ReadGuard &) = delete;
        ReadGuard &operator=(const ReadGuard &) = delete;
        ~ReadGuard() {
            if (!completed)
                self->abandon();
        }
    };

    void abandon() {
        open_ = false;
        auto onMessage = std::move(onMessage_);
        auto onClose = std::move(onClose_);
        onMessage_ = nullptr;
        onClose_ = nullptr;
        for (auto &q : queues_)
            q.clear();
        current_ = {};
    }

    void doRead() {
        auto guard = std::make_shared<ReadGuard>(this->shared_from_this());
        ws_.async_read(buffer_, [guard](beast::error_code ec, std::size_t) {
            guard->completed = true;
            const auto self = guard->self;
            if (ec) {
                self->fail(ec == websocket::error::closed
                               ? Error{ErrorCode::connectionLost, "connection closed by the remote side"}
                               : detail::toError(ec, "read"));
                return;
            }
            const auto data = self->buffer_.cdata();
            Bytes message(static_cast<const char *>(data.data()), static_cast<const char *>(data.data()) + data.size());
            self->buffer_.consume(self->buffer_.size());
            if (auto handler = self->onMessage_)
                handler(std::move(message));
            if (self->open_)
                self->doRead();
        });
    }

    void doWrite() {
        for (auto &q : queues_) {
            if (q.empty())
                continue;
            current_ = std::move(q.front());
            q.pop_front();
            writing_ = true;
            ws_.async_write(asio::buffer(current_.data), [self = this->shared_from_this()](beast::error_code ec,
                                                                                           std::size_t) {
                self->writing_ = false;
                if (ec) {
                    self->fail(detail::toError(ec, "write"));
                    return;
                }
                auto cb = std::move(self->current_.onWritten);
                self->current_ = {};
                if (cb)
                    cb();
                if (!self->open_)
                    return;
                bool more = false;
                for (auto &q2 : self->queues_)
                    more = more || !q2.empty();
                if (more)
                    self->doWrite();
                else if (self->closing_)
                    self->doClose();
            });
            return;
        }
        if (closing_)
            doClose();
    }

    void doClose() {
        ws_.async_close(websocket::close_code::normal, [self = this->shared_from_this()](beast::error_code) {
            self->fail(Error{ErrorCode::connectionLost, self->closeReason_});
        });
    }

    void fail(const Error &error) {
        if (!open_.exchange(false))
            return;
        for (auto &q : queues_)
            q.clear();
        closeError_ = error;
        beast::error_code ignored;
        beast::get_lowest_layer(ws_).socket().close(ignored);
        notifyClosed();
    }

    void notifyClosed() {
        auto cb = std::move(onClose_);
        onClose_ = nullptr;
        onMessage_ = nullptr;
        if (cb)
            cb(closeError_);
    }

    Ws ws_;
    beast::flat_buffer buffer_;
    std::array<std::deque<Outgoing>, 3> queues_;
    Outgoing current_;
    bool writing_ = false;
    bool reading_ = false;
    bool closing_ = false;
    std::string closeReason_ = "closed";
    std::atomic<bool> open_{true};
    MessageHandler onMessage_;
    CloseHandler onClose_;
    Error closeError_{ErrorCode::connectionLost, "connection closed"};
    std::string remote_;
    bool secure_;
    std::string fingerprint_;
};

std::string endpointText(const tcp::endpoint &ep) {
    const auto addr = ep.address().to_string();
    return (ep.address().is_v6() ? "[" + addr + "]" : addr) + ":" + std::to_string(ep.port());
}

void decorate(auto &ws, bool server) {
    const std::string agent = std::string("cyeip/") + std::string(libraryVersionString());
    if (server)
        ws.set_option(websocket::stream_base::decorator(
            [agent](websocket::response_type &res) { res.set(beast::http::field::server, agent); }));
    else
        ws.set_option(websocket::stream_base::decorator(
            [agent](websocket::request_type &req) { req.set(beast::http::field::user_agent, agent); }));
}

// Client side: resolve, TCP, optional TLS, WebSocket handshake.
class Connector : public std::enable_shared_from_this<Connector> {
public:
    Connector(asio::io_context &io, Url url, ConnectOptions options, ConnectHandler done)
        : resolver_(asio::make_strand(io)), url_(std::move(url)), options_(std::move(options)),
          done_(std::move(done)) {}

    void run() {
        if (url_.secure) {
            auto ctx = detail::makeClientContext(options_.tls);
            if (!ctx) {
                finish(ctx.error());
                return;
            }
            ctx_ = *ctx;
            tls_.emplace(resolver_.get_executor(), *ctx_);
        } else {
            plain_.emplace(resolver_.get_executor());
        }
        resolver_.async_resolve(url_.host, std::to_string(url_.port),
                                [self = shared_from_this()](beast::error_code ec, tcp::resolver::results_type r) {
                                    if (ec) {
                                        self->finish(detail::toError(ec, "cannot resolve " + self->url_.host));
                                        return;
                                    }
                                    self->onResolved(r);
                                });
    }

private:
    beast::tcp_stream &lowest() {
        return tls_ ? beast::get_lowest_layer(*tls_) : beast::get_lowest_layer(*plain_);
    }

    void onResolved(const tcp::resolver::results_type &results) {
        lowest().expires_after(options_.timeout);
        lowest().async_connect(results, [self = shared_from_this()](beast::error_code ec, const tcp::endpoint &ep) {
            if (ec) {
                self->finish(detail::toError(ec, "cannot connect to " + self->url_.host + ":" +
                                                     std::to_string(self->url_.port)));
                return;
            }
            self->remote_ = endpointText(ep);
            boost::system::error_code ignored;
            self->lowest().socket().set_option(tcp::no_delay(true), ignored);
            if (self->tls_)
                self->tlsHandshake();
            else
                self->wsHandshake();
        });
    }

    void tlsHandshake() {
        auto &stream = tls_->next_layer();
        if (!SSL_set_tlsext_host_name(stream.native_handle(), url_.host.c_str())) {
            finish(Error{ErrorCode::internal, "cannot set TLS server name"});
            return;
        }
        if (options_.tls.fingerprint.empty() && !options_.tls.insecureSkipVerify)
            stream.set_verify_callback(ssl::host_name_verification(url_.host));
        stream.async_handshake(ssl::stream_base::client, [self = shared_from_this()](beast::error_code ec) {
            if (ec) {
                std::string hint;
                if (self->options_.tls.fingerprint.empty())
                    hint = " (a self-signed host needs its fingerprint pinned)";
                self->finish(Error{ErrorCode::unauthenticated, "TLS handshake with " + self->url_.host +
                                                                   " failed: " + ec.message() + hint});
                return;
            }
            self->fingerprint_ = detail::fingerprintOf(self->tls_->next_layer().native_handle());
            if (!self->options_.tls.fingerprint.empty()) {
                const auto expected = normalizeFingerprint(self->options_.tls.fingerprint);
                if (!constantTimeEquals(expected, self->fingerprint_)) {
                    self->finish(Error{ErrorCode::unauthenticated, "certificate fingerprint mismatch: expected " +
                                                                       expected + ", got " + self->fingerprint_});
                    return;
                }
            }
            self->wsHandshake();
        });
    }

    void wsHandshake() {
        auto go = [this](auto &ws) {
            beast::get_lowest_layer(ws).expires_never();
            setTimeouts(ws, false);
            decorate(ws, false);
            std::string hostHeader = url_.host;
            if (!((url_.secure && url_.port == 443) || (!url_.secure && url_.port == 80)))
                hostHeader += ":" + std::to_string(url_.port);
            ws.async_handshake(hostHeader, url_.path, [self = shared_from_this()](beast::error_code ec) {
                if (ec) {
                    self->finish(detail::toError(ec, "WebSocket handshake with " + self->url_.text() + " failed"));
                    return;
                }
                self->succeed();
            });
        };
        if (tls_)
            go(*tls_);
        else
            go(*plain_);
    }

    void succeed() {
        std::shared_ptr<Connection> conn;
        if (tls_)
            conn = std::make_shared<WsConnection<TlsWs>>(std::move(*tls_), remote_, true, fingerprint_,
                                                         options_.maxMessageBytes);
        else
            conn = std::make_shared<WsConnection<PlainWs>>(std::move(*plain_), remote_, false, std::string(),
                                                           options_.maxMessageBytes);
        auto done = std::move(done_);
        done(std::move(conn));
    }

    void finish(Error error) {
        if (!done_)
            return;
        auto done = std::move(done_);
        done(std::move(error));
    }

    tcp::resolver resolver_;
    Url url_;
    ConnectOptions options_;
    ConnectHandler done_;
    std::shared_ptr<ssl::context> ctx_;
    std::optional<TlsWs> tls_;
    std::optional<PlainWs> plain_;
    std::string remote_;
    std::string fingerprint_;
};

// Server side.
class ListenerImpl final : public Listener, public std::enable_shared_from_this<ListenerImpl> {
public:
    ListenerImpl(asio::io_context &io, std::shared_ptr<ssl::context> ctx, AcceptHandler onAccept, std::size_t maxMessage)
        : io_(io), acceptor_(asio::make_strand(io)), ctx_(std::move(ctx)), onAccept_(std::move(onAccept)),
          maxMessage_(maxMessage) {}

    Result<void> open(const std::string &host, std::uint16_t port) {
        boost::system::error_code ec;
        auto address = asio::ip::make_address(host == "localhost" ? "127.0.0.1" : host, ec);
        if (ec)
            return Error{ErrorCode::invalidArgument, "invalid listen address '" + host + "': " + ec.message()};
        tcp::endpoint ep(address, port);
        acceptor_.open(ep.protocol(), ec);
        if (!ec)
            acceptor_.set_option(asio::socket_base::reuse_address(true), ec);
        if (!ec)
            acceptor_.bind(ep, ec);
        if (!ec)
            acceptor_.listen(asio::socket_base::max_listen_connections, ec);
        if (ec)
            return Error{ErrorCode::unavailable, "cannot listen on " + endpointText(ep) + ": " + ec.message()};
        local_ = acceptor_.local_endpoint(ec);
        return {};
    }

    void startAccepting() { doAccept(); }

    std::uint16_t port() const override { return local_.port(); }
    std::string address() const override { return endpointText(local_); }
    bool secure() const override { return ctx_ != nullptr; }
    void close() override {
        asio::post(acceptor_.get_executor(), [self = shared_from_this()] {
            boost::system::error_code ignored;
            self->acceptor_.close(ignored);
        });
    }

private:
    void doAccept() {
        acceptor_.async_accept(asio::make_strand(io_), [self = shared_from_this()](beast::error_code ec,
                                                                                   tcp::socket socket) {
            if (ec == asio::error::operation_aborted || !self->acceptor_.is_open())
                return;
            if (!ec)
                self->onSocket(std::move(socket));
            self->doAccept();
        });
    }

    void onSocket(tcp::socket socket) {
        boost::system::error_code ec;
        socket.set_option(tcp::no_delay(true), ec);
        const std::string remote = endpointText(socket.remote_endpoint(ec));
        auto self = shared_from_this();
        if (ctx_) {
            auto ws = std::make_shared<TlsWs>(std::move(socket), *ctx_);
            beast::get_lowest_layer(*ws).expires_after(std::chrono::seconds(20));
            ws->next_layer().async_handshake(ssl::stream_base::server, [self, ws, remote](beast::error_code hec) {
                if (hec)
                    return; // not a TLS client, or aborted: drop silently
                self->acceptWs(ws, remote, true);
            });
        } else {
            auto ws = std::make_shared<PlainWs>(std::move(socket));
            self->acceptWs(ws, remote, false);
        }
    }

    template <class Ws> void acceptWs(std::shared_ptr<Ws> ws, std::string remote, bool secure) {
        beast::get_lowest_layer(*ws).expires_never();
        setTimeouts(*ws, true);
        decorate(*ws, true);
        ws->async_accept([self = shared_from_this(), ws, remote, secure](beast::error_code ec) {
            if (ec)
                return;
            auto conn = std::make_shared<WsConnection<Ws>>(std::move(*ws), remote, secure, std::string(),
                                                           self->maxMessage_);
            if (self->onAccept_)
                self->onAccept_(std::move(conn));
        });
    }

    asio::io_context &io_;
    tcp::acceptor acceptor_;
    std::shared_ptr<ssl::context> ctx_;
    AcceptHandler onAccept_;
    std::size_t maxMessage_;
    tcp::endpoint local_;
};

} // namespace

void connect(IoThread &io, const Url &url, const ConnectOptions &options, ConnectHandler done) {
    auto connector = std::make_shared<Connector>(detail::context(io), url, options, std::move(done));
    asio::post(detail::context(io), [connector] { connector->run(); });
}

Result<std::shared_ptr<Listener>> Listener::listen(IoThread &io, const std::string &host, std::uint16_t port,
                                                   const ServerTls &tls, AcceptHandler onAccept,
                                                   std::size_t maxMessageBytes) {
    std::shared_ptr<ssl::context> ctx;
    if (tls.enabled) {
        auto made = detail::makeServerContext(tls, nullptr);
        if (!made)
            return made.error();
        ctx = *made;
    }
    auto listener = std::make_shared<ListenerImpl>(detail::context(io), ctx, std::move(onAccept), maxMessageBytes);
    auto opened = listener->open(host, port);
    if (!opened)
        return opened.error();
    listener->startAccepting();
    return std::shared_ptr<Listener>(listener);
}

} // namespace cyeip::net
