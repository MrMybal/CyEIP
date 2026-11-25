// End-to-end tests of the protocol: a host and a client runtime in the same
// process, talking over loopback WebSockets (plain, TLS, reverse, relay).

#include "Check.h"
#include "TestCapabilities.h"

#include <cyeip/CyEIP.h>

#include <boost/asio.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <fstream>
#include <future>
#include <thread>

using namespace std::chrono_literals;
using namespace testcaps;

namespace {

cyeip::RuntimeOptions options(const char *app = "cyeip.tests") {
    cyeip::RuntimeOptions o;
    o.appId = app;
    o.appVersion = "1.0.0";
    o.workerThreads = 4;
    o.log = [](cyeip::LogLevel, std::string_view) {};
    return o;
}

void provideRemote(cyeip::Runtime &rt, std::atomic<int> *calls = nullptr) {
    rt.provide<Upper>([calls](const UpperRequest &req, cyeip::Emitter<Upper> &) {
        if (calls)
            ++*calls;
        UpperResult r{req.text};
        std::transform(r.text.begin(), r.text.end(), r.text.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        r.text += " (remote)";
        return r;
    });
    rt.provide<Count>([](const CountRequest &req, cyeip::Emitter<Count> &out) {
        int i = 0;
        for (; i < req.count && !out.cancelled(); ++i) {
            out.chunk({req.prefix + std::to_string(i), i});
            out.progress(static_cast<float>(i + 1) / static_cast<float>(req.count), "counting");
            if (req.delayMs)
                std::this_thread::sleep_for(std::chrono::milliseconds(req.delayMs));
        }
        return CountResult{i};
    });
    rt.provide<Echo>([](const EchoRequest &req, cyeip::Emitter<Echo> &out) {
        EchoResult r;
        while (auto in = out.nextInput()) {
            ++r.received;
            out.chunk({req.tag + ":" + in->text});
        }
        return r;
    });
    rt.provide<AppendFile>([](const FileRequest &req, cyeip::Emitter<AppendFile> &out) -> cyeip::Result<FileResult> {
        auto data = req.input.readAll();
        if (!data)
            return data.error();
        data->insert(data->end(), req.suffix.begin(), req.suffix.end());
        const auto path = out.outputPath("appended.txt");
        std::ofstream(path, std::ios::binary).write(data->data(), static_cast<std::streamsize>(data->size()));
        auto produced = cyeip::Resource::fromFile(path, "text/plain");
        if (!produced)
            return produced.error();
        return FileResult{*produced, req.input.size(), req.input.digest()};
    });
}

void provideSnapshots(cyeip::Runtime &rt) {
    rt.provide<Snapshots>([](const SnapshotRequest &req, cyeip::Emitter<Snapshots> &out) {
        for (int i = 0; i < req.count; ++i) {
            const auto path = out.outputPath("snapshot-" + std::to_string(i) + ".txt");
            std::ofstream(path) << "snapshot " << i;
            out.chunk({i, *cyeip::Resource::fromFile(path, "text/plain")});
        }
        return SnapshotResult{req.count};
    });
}

// A TCP relay between a client and a host that the test can cut, to simulate a network drop.
class CuttableProxy {
public:
    explicit CuttableProxy(std::uint16_t target)
        : acceptor_(io_, boost::asio::ip::tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0)),
          target_(target) {
        accept();
        thread_ = std::thread([this] { io_.run(); });
    }
    ~CuttableProxy() {
        boost::asio::post(io_, [this] {
            boost::system::error_code ec;
            acceptor_.close(ec);
            cutNow();
        });
        io_.stop();
        if (thread_.joinable())
            thread_.join();
    }
    std::uint16_t port() const { return acceptor_.local_endpoint().port(); }
    void cut() {
        boost::asio::post(io_, [this] { cutNow(); });
    }
    std::atomic<int> connections{0};

private:
    using Socket = boost::asio::ip::tcp::socket;
    struct Pipe {
        std::shared_ptr<Socket> a, b;
    };
    void cutNow() {
        for (auto &p : pipes_) {
            boost::system::error_code ec;
            p.a->close(ec);
            p.b->close(ec);
        }
        pipes_.clear();
    }
    void accept() {
        auto client = std::make_shared<Socket>(io_);
        acceptor_.async_accept(*client, [this, client](boost::system::error_code ec) {
            if (ec)
                return;
            auto upstream = std::make_shared<Socket>(io_);
            boost::system::error_code cec;
            upstream->connect({boost::asio::ip::make_address("127.0.0.1"), target_}, cec);
            if (!cec) {
                ++connections;
                pipes_.push_back({client, upstream});
                pump(client, upstream);
                pump(upstream, client);
            }
            accept();
        });
    }
    void pump(std::shared_ptr<Socket> from, std::shared_ptr<Socket> to) {
        auto buffer = std::make_shared<std::array<char, 16384>>();
        from->async_read_some(boost::asio::buffer(*buffer), [this, from, to, buffer](boost::system::error_code ec,
                                                                                     std::size_t n) {
            if (ec) {
                boost::system::error_code ignored;
                to->close(ignored);
                return;
            }
            boost::system::error_code wec;
            boost::asio::write(*to, boost::asio::buffer(buffer->data(), n), wec);
            if (!wec)
                pump(from, to);
        });
    }
    boost::asio::io_context io_;
    boost::asio::ip::tcp::acceptor acceptor_;
    std::uint16_t target_;
    std::vector<Pipe> pipes_;
    std::thread thread_;
};

bool waitFor(cyeip::Runtime &rt, const std::function<bool()> &condition, std::chrono::milliseconds timeout = 10s) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end) {
        if (condition())
            return true;
        rt.pollFor(20ms);
    }
    return condition();
}

bool connected(const cyeip::peer::Peer &p) {
    return p.connection().state == cyeip::ConnectionState::connected;
}

std::string tempDir(const std::string &name) {
    auto dir = std::filesystem::temp_directory_path() / ("cyeip-test-" + name);
    std::filesystem::create_directories(dir);
    return dir.string();
}

cyeip::host::HostOptions plainHost(const std::string &token = "secret-token") {
    cyeip::host::HostOptions o;
    o.listen = "127.0.0.1:0";
    o.tls = false;
    o.token = token;
    return o;
}

cyeip::peer::PeerOptions plainPeer(std::uint16_t port, const std::string &token = "secret-token") {
    cyeip::peer::PeerOptions o;
    o.url = "ws://127.0.0.1:" + std::to_string(port);
    o.token = token;
    o.connectWaitMs = 5000;
    return o;
}

} // namespace

CYEIP_TEST(net_frame_roundtrip) {
    auto frame = cyeip::net::makeFrame(cyeip::net::MessageType::call, 42, cyeip::net::CallMeta{"a.b", 2, 1, {"x"}},
                                       cyeip::Bytes{'p', 'q'});
    auto bytes = cyeip::net::encodeFrame(frame);
    CYEIP_CHECK(bytes.size() == cyeip::net::frameHeaderSize + frame.meta.size() + 2);
    auto back = cyeip::net::decodeFrame(bytes);
    CYEIP_CHECK(back.ok());
    CYEIP_CHECK(back.ok() && back->type == cyeip::net::MessageType::call && back->job == 42);
    auto meta = cyeip::net::readMeta<cyeip::net::CallMeta>(*back);
    CYEIP_CHECK(meta.ok() && meta->capability == "a.b" && meta->major == 2 && meta->resources.size() == 1);
    CYEIP_CHECK(back.ok() && back->payload == cyeip::Bytes({'p', 'q'}));
    // Truncated, oversized metadata, unknown type.
    CYEIP_CHECK(!cyeip::net::decodeFrame(std::span<const char>(bytes.data(), 10)).ok());
    auto bad = bytes;
    bad[12] = 0x7f;
    CYEIP_CHECK(!cyeip::net::decodeFrame(bad).ok());
    bad = bytes;
    bad[0] = static_cast<char>(200 - 256);
    CYEIP_CHECK(!cyeip::net::decodeFrame(bad).ok());
}

// The last reference to an IoThread released by one of its own handlers: the thread cannot
// join itself, so it must keep the context alive until run() returns.
CYEIP_TEST(net_iothread_released_from_its_own_thread) {
    auto io = std::make_shared<cyeip::net::IoThread>();
    std::promise<void> released, handOver;
    auto done = released.get_future();
    auto go = handOver.get_future().share();
    std::atomic<bool> pendingRan{false};
    // Still pending when the IoThread goes away: destroyed with the context, never run.
    auto pending = io->schedule(std::chrono::seconds(30), [&pendingRan] { pendingRan = true; });
    // Whoever calls post() must hold a reference: hand the last one over only once post()
    // has returned.
    io->post([owner = io, go, &released]() mutable {
        go.wait();
        owner.reset();
        released.set_value();
    });
    io.reset();
    handOver.set_value();
    CYEIP_CHECK(done.wait_for(5s) == std::future_status::ready);
    std::this_thread::sleep_for(100ms); // the detached thread finishes and frees the context
    pending.reset();                    // a handle that outlives its IoThread must be harmless
    CYEIP_CHECK(!pendingRan);
}

CYEIP_TEST(net_url_parsing) {
    auto u = cyeip::net::parseUrl("wss://example.com/cyeip");
    CYEIP_CHECK(u.ok() && u->secure && u->host == "example.com" && u->port == 443 && u->path == "/cyeip");
    u = cyeip::net::parseUrl("ws://[::1]:7777");
    CYEIP_CHECK(u.ok() && !u->secure && u->host == "::1" && u->port == 7777);
    u = cyeip::net::parseUrl("https://abc.trycloudflare.com");
    CYEIP_CHECK(u.ok() && u->secure && u->port == 443);
    CYEIP_CHECK(!cyeip::net::parseUrl("ftp://x").ok());
    CYEIP_CHECK(!cyeip::net::parseUrl("wss://user:pw@x").ok());
    CYEIP_CHECK(!cyeip::net::parseUrl("ws://x:99999").ok());
    auto hp = cyeip::net::parseHostPort(":7777", 1);
    CYEIP_CHECK(hp.ok() && hp->first == "0.0.0.0" && hp->second == 7777);
    CYEIP_CHECK(cyeip::net::normalizeFingerprint("ab cd:EF") == "sha256:AB:CD:EF");
    CYEIP_CHECK(cyeip::net::randomSecret().size() >= 22);
    CYEIP_CHECK(cyeip::net::constantTimeEquals("abc", "abc") && !cyeip::net::constantTimeEquals("abc", "abd"));
}

CYEIP_TEST(net_remote_unary_stream_bidi) {
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    CYEIP_CHECK(host.port() != 0);

    cyeip::Runtime rt(options());
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
    rt.setDefaultRoute({"peer:box", {}});
    std::vector<cyeip::ConnectionEvent> events;
    rt.onConnection([&](const cyeip::ConnectionEvent &e) { events.push_back(e); });
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    auto status = peer.connection();
    CYEIP_CHECK(status.remote.has_value() && status.remote->app == "cyeip.tests");
    CYEIP_CHECK(status.remote.has_value() && status.remote->capabilities.size() == 4);

    auto upper = rt.start<Upper>({"hi"});
    auto r1 = upper.wait(10s);
    CYEIP_CHECK(r1.ok() && r1->text == "HI (remote)");
    CYEIP_CHECK(upper.provider() == "peer:box");

    std::vector<std::string> chunks;
    auto count = rt.start<Count>({5, 0, "c"});
    count.onChunk([&](const CountChunk &c) { chunks.push_back(c.text); });
    auto r2 = count.wait(10s);
    CYEIP_CHECK(r2.ok() && r2->emitted == 5);
    CYEIP_CHECK(chunks.size() == 5 && chunks.back() == "c4");
    CYEIP_CHECK(count.progress().fraction == 1.0f);

    std::vector<std::string> echoes;
    auto echo = rt.start<Echo>({"r"});
    echo.onChunk([&](const EchoChunk &c) { echoes.push_back(c.text); });
    echo.send({"one"});
    echo.send({"two"});
    echo.closeInput();
    auto r3 = echo.wait(10s);
    CYEIP_CHECK(r3.ok() && r3->received == 2);
    CYEIP_CHECK(echoes.size() == 2 && echoes[1] == "r:two");

    waitFor(rt, [&] { return !events.empty() && events.back().status.state == cyeip::ConnectionState::connected; }, 3s);
    CYEIP_CHECK(!events.empty());
    CYEIP_CHECK(!events.empty() && events.back().status.state == cyeip::ConnectionState::connected);
    CYEIP_CHECK(host.clients() == 1);
}

CYEIP_TEST(net_remote_cancel) {
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    cyeip::Runtime rt(options());
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
    rt.setDefaultRoute({"peer:box", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    auto job = rt.start<Count>({100000, 2});
    CYEIP_CHECK(waitFor(rt, [&] { return job.takeChunks().size() > 0; }));
    job.cancel();
    auto r = job.wait(10s);
    CYEIP_CHECK(!r.ok() && r.error().code == cyeip::ErrorCode::cancelled);
}

CYEIP_TEST(net_wrong_token_fails_and_falls_back) {
    cyeip::Runtime hostRt(options());
    std::atomic<int> remoteCalls{0};
    provideRemote(hostRt, &remoteCalls);
    cyeip::host::Host host(hostRt, plainHost("right"));
    CYEIP_CHECK(host.start().ok());

    cyeip::Runtime rt(options());
    rt.provide<Upper>([](const UpperRequest &r, cyeip::Emitter<Upper> &) { return UpperResult{r.text + " (local)"}; });
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port(), "wrong"));
    rt.setDefaultRoute({"peer:box", {"local"}});
    CYEIP_CHECK(waitFor(rt, [&] { return peer.connection().state == cyeip::ConnectionState::failed; }));
    auto status = peer.connection();
    CYEIP_CHECK(status.lastError && status.lastError->code == cyeip::ErrorCode::unauthenticated);
    auto r = rt.start<Upper>({"x"}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "x (local)");
    CYEIP_CHECK(remoteCalls == 0);
}

CYEIP_TEST(net_other_application_refused) {
    cyeip::Runtime hostRt(options("cyeip.other"));
    provideRemote(hostRt);
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    cyeip::Runtime rt(options());
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
    CYEIP_CHECK(waitFor(rt, [&] { return peer.connection().state == cyeip::ConnectionState::failed; }));
    auto status = peer.connection();
    CYEIP_CHECK(status.lastError && status.lastError->code == cyeip::ErrorCode::permissionDenied);
}

CYEIP_TEST(net_host_unreachable_falls_back) {
    cyeip::Runtime rt(options());
    rt.provide<Upper>([](const UpperRequest &r, cyeip::Emitter<Upper> &) { return UpperResult{r.text + " (local)"}; });
    auto o = plainPeer(1); // nothing listens on port 1
    o.connectWaitMs = 300;
    cyeip::peer::addPeer(rt, "down", o);
    rt.setDefaultRoute({"peer:down", {"local"}});
    auto job = rt.start<Upper>({"y"});
    auto r = job.wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "y (local)");
    CYEIP_CHECK(job.provider() == "local");
}

// A job started right after addPeer(), before the network thread has even begun to
// connect, waits for that connection instead of going straight to the fallback.
CYEIP_TEST(net_job_started_before_connection_waits) {
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    for (int round = 0; round < 5; ++round) {
        cyeip::Runtime rt(options());
        rt.provide<Upper>([](const UpperRequest &r, cyeip::Emitter<Upper> &) { return UpperResult{r.text + " (local)"}; });
        cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
        rt.setDefaultRoute({"peer:box", {"local"}});
        auto job = rt.start<Upper>({"now"});
        auto r = job.wait(10s);
        CYEIP_CHECK(r.ok() && r->text == "NOW (remote)");
        CYEIP_CHECK(job.provider() == "peer:box");
    }
}

CYEIP_TEST(net_tls_pinned_and_mismatch) {
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    auto ho = plainHost();
    ho.tls = true;
    ho.certDirectory = tempDir("tls-host");
    cyeip::host::Host host(hostRt, ho);
    CYEIP_CHECK(host.start().ok());
    CYEIP_CHECK(host.fingerprint().rfind("sha256:", 0) == 0);

    cyeip::Runtime rt(options());
    auto po = plainPeer(host.port());
    po.url = "wss://127.0.0.1:" + std::to_string(host.port());
    po.fingerprint = host.fingerprint();
    auto &good = cyeip::peer::addPeer(rt, "tls", po);
    CYEIP_CHECK(waitFor(rt, [&] { return connected(good); }));
    auto r = rt.start<Upper>({"tls"}, {"peer:tls"}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "TLS (remote)");

    po.fingerprint = "sha256:00:11:22:33";
    auto &bad = cyeip::peer::addPeer(rt, "badpin", po);
    CYEIP_CHECK(waitFor(rt, [&] { return bad.connection().state == cyeip::ConnectionState::failed; }));
    auto status = bad.connection();
    CYEIP_CHECK(status.lastError && status.lastError->message.find("fingerprint mismatch") != std::string::npos);

    // Without a pin, a self-signed host is not trusted.
    po.fingerprint.clear();
    auto &unpinned = cyeip::peer::addPeer(rt, "unpinned", po);
    CYEIP_CHECK(waitFor(rt, [&] { return unpinned.connection().state == cyeip::ConnectionState::failed; }));
}

CYEIP_TEST(net_host_refuses_plain_public_listen) {
    cyeip::Runtime hostRt(options());
    auto o = plainHost();
    o.listen = "0.0.0.0:0";
    cyeip::host::Host host(hostRt, o);
    auto started = host.start();
    CYEIP_CHECK(!started.ok() && started.error().code == cyeip::ErrorCode::permissionDenied);
}

CYEIP_TEST(net_expose_subset) {
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    auto o = plainHost();
    o.expose = {"test.count"};
    cyeip::host::Host host(hostRt, o);
    CYEIP_CHECK(host.start().ok());
    CYEIP_CHECK(host.exposed().size() == 1);
    cyeip::Runtime rt(options());
    rt.provide<Upper>([](const UpperRequest &r, cyeip::Emitter<Upper> &) { return UpperResult{r.text + " (local)"}; });
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
    rt.setDefaultRoute({"peer:box", {"local"}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    CYEIP_CHECK(peer.supports(cyeip::bindingOf<Upper>()) == cyeip::Support::no);
    auto r = rt.start<Upper>({"z"}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "z (local)");
    auto o2 = plainHost();
    o2.expose = {"not.there"};
    cyeip::host::Host broken(hostRt, o2);
    CYEIP_CHECK(!broken.start().ok());
}

CYEIP_TEST(net_resources_upload_and_download) {
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    cyeip::Runtime rt(options());
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
    rt.setDefaultRoute({"peer:box", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));

    // 600 KB: three upload chunks.
    const auto input = std::filesystem::path(tempDir("res")) / "input.bin";
    std::string content(600 * 1024, 'x');
    content += "end";
    std::ofstream(input, std::ios::binary) << content;
    auto resource = cyeip::Resource::fromFile(input, "application/octet-stream");
    CYEIP_CHECK(resource.ok());
    auto job = rt.start<AppendFile>({*resource, "+suffix"});
    auto r = job.wait(20s);
    CYEIP_CHECK(r.ok());
    if (!r.ok())
        return;
    CYEIP_CHECK(r->inputSize == content.size());
    CYEIP_CHECK(r->inputDigest == resource->digest());
    CYEIP_CHECK(r->output.available());
    CYEIP_CHECK(r->output.localPath().string().find("appended") != std::string::npos);
    auto produced = r->output.readAll();
    CYEIP_CHECK(produced.ok() && produced->size() == content.size() + 7);
    CYEIP_CHECK(produced.ok() && std::string(produced->end() - 7, produced->end()) == "+suffix");
    // Second call: the input is already in the host cache.
    auto r2 = rt.start<AppendFile>({*resource, "!"}).wait(20s);
    CYEIP_CHECK(r2.ok() && r2->inputDigest == resource->digest());
    // In-memory resource.
    auto r3 = rt.start<AppendFile>({cyeip::Resource::fromBytes({'a', 'b'}, "text/plain", "mem.txt"), "c"}).wait(20s);
    CYEIP_CHECK(r3.ok() && r3->output.readAll().ok() && r3->output.readAll()->size() == 3);
}

CYEIP_TEST(net_reverse_connection) {
    cyeip::Runtime rt(options());
    auto po = plainPeer(0);
    po.url.clear();
    po.listen = "127.0.0.1:0";
    po.tls = true;
    po.certDirectory = tempDir("reverse-peer");
    auto &peer = cyeip::peer::addPeer(rt, "back", po);
    rt.setDefaultRoute({"peer:back", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return peer.listeningPort() != 0; }));
    CYEIP_CHECK(peer.connection().state == cyeip::ConnectionState::listening);

    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    auto ho = plainHost();
    ho.listenEnabled = false;
    ho.connectTo = "wss://127.0.0.1:" + std::to_string(peer.listeningPort());
    ho.fingerprint = peer.fingerprint();
    cyeip::host::Host host(hostRt, ho);
    CYEIP_CHECK(host.start().ok());
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    auto r = rt.start<Upper>({"rev"}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "REV (remote)");
}

CYEIP_TEST(net_relay_pairing) {
    cyeip::net::IoThread relayIo;
    cyeip::net::RelayServerOptions ro;
    ro.listen = "127.0.0.1:0";
    ro.tls.enabled = false;
    ro.key = "relay-key";
    auto relay = cyeip::net::RelayServer::start(relayIo, ro);
    CYEIP_CHECK(relay.ok());
    if (!relay.ok())
        return;
    const std::string relayUrl = "ws://127.0.0.1:" + std::to_string((*relay)->port());

    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    auto ho = plainHost();
    ho.listenEnabled = false;
    ho.relay = relayUrl;
    ho.relayKey = "relay-key";
    cyeip::host::Host host(hostRt, ho);
    CYEIP_CHECK(host.start().ok());
    CYEIP_CHECK(host.room().size() >= 16);
    CYEIP_CHECK(waitFor(hostRt, [&] { return (*relay)->rooms() == 1; }));

    cyeip::Runtime rt(options());
    auto po = plainPeer(0);
    po.url.clear();
    po.relay = relayUrl;
    po.room = host.room();
    auto &peer = cyeip::peer::addPeer(rt, "colab", po);
    rt.setDefaultRoute({"peer:colab", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    auto r = rt.start<Upper>({"relayed"}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "RELAYED (remote)");
    std::vector<std::string> chunks;
    auto c = rt.start<Count>({3});
    c.onChunk([&](const CountChunk &x) { chunks.push_back(x.text); });
    CYEIP_CHECK(c.wait(10s).ok() && chunks.size() == 3);
    CYEIP_CHECK((*relay)->sessions() == 1);

    // A client in an unknown room fails; a host with a wrong relay key is refused.
    auto bad = plainPeer(0);
    bad.url.clear();
    bad.relay = relayUrl;
    bad.room = "no-such-room-0000000";
    bad.reconnectMaxMs = 1000;
    auto &lost = cyeip::peer::addPeer(rt, "lost", bad);
    CYEIP_CHECK(waitFor(rt, [&] { return lost.connection().state == cyeip::ConnectionState::reconnecting; }));

    cyeip::Runtime otherRt(options());
    auto wrongKey = plainHost();
    wrongKey.listenEnabled = false;
    wrongKey.relay = relayUrl;
    wrongKey.relayKey = "nope";
    std::vector<cyeip::ConnectionEvent> hostEvents;
    otherRt.onConnection([&](const cyeip::ConnectionEvent &e) { hostEvents.push_back(e); });
    cyeip::host::Host refused(otherRt, wrongKey);
    CYEIP_CHECK(refused.start().ok());
    CYEIP_CHECK(waitFor(otherRt, [&] {
        return std::any_of(hostEvents.begin(), hostEvents.end(),
                           [](auto &e) { return e.status.state == cyeip::ConnectionState::failed; });
    }));
    (*relay)->stop();
}

CYEIP_TEST(net_resume_after_network_drop) {
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    CuttableProxy proxy(host.port());

    cyeip::Runtime rt(options());
    auto po = plainPeer(proxy.port());
    po.reconnectMaxMs = 500;
    auto &peer = cyeip::peer::addPeer(rt, "flaky", po);
    rt.setDefaultRoute({"peer:flaky", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));

    std::vector<int> indexes;
    auto job = rt.start<Count>({30, 40, "t"});
    job.onChunk([&](const CountChunk &c) { indexes.push_back(c.index); });
    CYEIP_CHECK(waitFor(rt, [&] { return indexes.size() >= 5; }));
    proxy.cut(); // the job keeps running on the host while the client reconnects
    auto result = job.wait(30s);
    CYEIP_CHECK(result.ok());
    CYEIP_CHECK(result.ok() && result->emitted == 30);
    CYEIP_CHECK(indexes.size() == 30);
    bool ordered = true;
    for (std::size_t i = 0; i < indexes.size(); ++i)
        ordered = ordered && indexes[i] == static_cast<int>(i);
    CYEIP_CHECK(ordered);
    CYEIP_CHECK(proxy.connections >= 2);
    CYEIP_CHECK(job.provider() == "peer:flaky");
}

CYEIP_TEST(net_resume_refused_after_host_restart) {
    cyeip::Runtime rt(options());
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    auto o = plainHost();
    o.resumeGraceMs = 500;
    auto host = std::make_unique<cyeip::host::Host>(hostRt, o);
    CYEIP_CHECK(host->start().ok());
    auto po = plainPeer(host->port());
    po.reconnectMaxMs = 300;
    auto &peer = cyeip::peer::addPeer(rt, "short", po);
    rt.setDefaultRoute({"peer:short", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    auto job = rt.start<Count>({1000, 20});
    CYEIP_CHECK(waitFor(rt, [&] { return job.takeChunks().size() > 0; }));
    host.reset(); // the host goes away with the session
    auto r = job.wait(20s);
    CYEIP_CHECK(!r.ok() && r.error().code == cyeip::ErrorCode::connectionLost);
}

CYEIP_TEST(net_resources_in_chunks) {
    cyeip::Runtime hostRt(options());
    provideSnapshots(hostRt);
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    cyeip::Runtime rt(options());
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
    rt.setDefaultRoute({"peer:box", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    std::vector<std::string> contents;
    std::vector<int> order;
    auto job = rt.start<Snapshots>({3});
    job.onChunk([&](const SnapshotChunk &c) {
        order.push_back(c.index);
        auto data = c.file.readAll();
        contents.push_back(data ? std::string(data->begin(), data->end()) : std::string("<missing>"));
    });
    auto r = job.wait(20s);
    CYEIP_CHECK(r.ok() && r->produced == 3);
    CYEIP_CHECK(contents.size() == 3);
    CYEIP_CHECK(contents.size() == 3 && contents[0] == "snapshot 0" && contents[2] == "snapshot 2");
    CYEIP_CHECK(order == std::vector<int>({0, 1, 2}));
}

CYEIP_TEST(net_relay_end_to_end_wrong_token) {
    cyeip::net::IoThread relayIo;
    cyeip::net::RelayServerOptions ro;
    ro.listen = "127.0.0.1:0";
    ro.tls.enabled = false;
    auto relay = cyeip::net::RelayServer::start(relayIo, ro);
    CYEIP_CHECK(relay.ok());
    if (!relay.ok())
        return;
    const std::string relayUrl = "ws://127.0.0.1:" + std::to_string((*relay)->port());
    cyeip::Runtime hostRt(options());
    provideRemote(hostRt);
    auto ho = plainHost("the-right-token");
    ho.listenEnabled = false;
    ho.relay = relayUrl;
    cyeip::host::Host host(hostRt, ho);
    CYEIP_CHECK(host.start().ok());
    CYEIP_CHECK(waitFor(hostRt, [&] { return (*relay)->rooms() == 1; }));

    cyeip::Runtime rt(options());
    auto po = plainPeer(0, "a-wrong-token");
    po.url.clear();
    po.relay = relayUrl;
    po.room = host.room();
    auto &peer = cyeip::peer::addPeer(rt, "e2e", po);
    CYEIP_CHECK(waitFor(rt, [&] { return peer.connection().state == cyeip::ConnectionState::failed; }));
    auto status = peer.connection();
    CYEIP_CHECK(status.lastError && status.lastError->message.find("key confirmation failed") != std::string::npos);
    (*relay)->stop();
}

CYEIP_TEST(net_resources_in_inputs) {
    cyeip::Runtime hostRt(options());
    hostRt.provide<Collect>([](const CollectRequest &, cyeip::Emitter<Collect> &out) {
        CollectResult r;
        while (auto in = out.nextInput()) {
            auto data = in->file.readAll();
            out.chunk({data ? std::string(data->begin(), data->end()) : std::string("<missing>")});
            ++r.files;
        }
        return r;
    });
    cyeip::host::Host host(hostRt, plainHost());
    CYEIP_CHECK(host.start().ok());
    cyeip::Runtime rt(options());
    auto &peer = cyeip::peer::addPeer(rt, "box", plainPeer(host.port()));
    rt.setDefaultRoute({"peer:box", {}});
    CYEIP_CHECK(waitFor(rt, [&] { return connected(peer); }));
    std::vector<std::string> echoed;
    auto job = rt.start<Collect>({});
    job.onChunk([&](const CollectChunk &c) { echoed.push_back(c.content); });
    job.send({cyeip::Resource::fromBytes({'o', 'n', 'e'}, "text/plain", "1.txt")});
    job.send({cyeip::Resource::fromBytes(std::vector<char>(300 * 1024, 'z'), "text/plain", "big.txt")});
    job.send({cyeip::Resource::fromBytes({'o', 'n', 'e'}, "text/plain", "again.txt")}); // already on the host
    job.closeInput();
    auto r = job.wait(20s);
    CYEIP_CHECK(r.ok() && r->files == 3);
    CYEIP_CHECK(echoed.size() == 3);
    CYEIP_CHECK(echoed.size() == 3 && echoed[0] == "one" && echoed[1].size() == 300 * 1024 && echoed[2] == "one");
}
